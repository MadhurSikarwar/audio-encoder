#include "Encode.h"
#include <random>

namespace yosegi
{
const std::vector<FormatSpec>& formats()
{
    static const std::vector<int> all { 44100, 48000, 88200, 96000, 192000 };
    static const std::vector<FormatSpec> f { { "wav", "WAV", "wav", all, { 16, 24, 32 }, false }, { "flac", "FLAC", "flac", all, { 16, 24 }, false }, { "mp3", "MP3", "mp3", { 44100, 48000 }, {}, true }, { "aac", "AAC (M4A)", "m4a", { 44100, 48000, 88200, 96000 }, {}, true }, { "opus", "Opus", "opus", { 48000 }, {}, true }, { "mp4", "Video (MP4)", "mp4", { 44100, 48000 }, {}, true } };
    return f;
}
const FormatSpec& format (const String& k) { for (auto& f : formats()) if (k == f.key) return f; return formats().front(); }
int maxBitrate (const ExportSettings& s) { return s.format == "mp3" ? 320 : 256 * s.channels; }

ExportSettings fitted (ExportSettings s, int rate)
{
    const auto& f = format (s.format); s.format = f.key; auto has = [] (auto& v, int x) { return std::find (v.begin(), v.end(), x) != v.end(); };
    if (! has (f.rates, s.sampleRate)) s.sampleRate = has (f.rates, rate) ? rate : 48000; if (! f.depths.empty() && ! has (f.depths, s.bitDepth)) s.bitDepth = 24;
    s.channels = juce::jlimit (1, 2, s.channels); s.bitrate = juce::jlimit (32, maxBitrate (s), s.bitrate); s.quality = juce::jlimit (0, 9, s.quality); return s;
}

std::optional<double> estimateSize (const ExportSettings& s, double secs)
{
    static const double vbr[] { 245, 225, 190, 175, 165, 130, 115, 100, 85, 65 }; const double pcm = secs * s.sampleRate * s.channels * (s.bitDepth / 8); if (s.format == "wav") return pcm; if (s.format == "flac") return pcm * 0.62;
    if (s.vbr && s.format == "mp3") return secs * vbr[s.quality] * 125 * (s.channels == 1 ? 0.6 : 1); if (s.vbr && s.format != "opus") return {}; return secs * s.bitrate * 125.0;
}

static juce::StringArray codecArgs (const ExportSettings& s)
{
    const auto br = String (s.bitrate) + "k";
    if (s.format == "wav") return { "-c:a", s.bitDepth == 16 ? "pcm_s16le" : s.bitDepth == 24 ? "pcm_s24le" : "pcm_f32le", "-rf64", "auto" };
    if (s.format == "flac") { juce::StringArray a { "-c:a", "flac", "-compression_level", "8" }; if (s.bitDepth == 24) a.addArray ({ "-sample_fmt", "s32", "-bits_per_raw_sample", "24" }); else a.addArray ({ "-sample_fmt", "s16" }); return a; }
    if (s.format == "mp3") return { "-c:a", "libmp3lame", "-compression_level", "0", "-id3v2_version", "3", s.vbr ? "-q:a" : "-b:a", s.vbr ? String (s.quality) : br };
    if (s.format == "opus") return { "-c:a", "libopus", "-application", "audio", "-compression_level", "10", "-b:a", br, "-vbr", s.vbr ? "on" : "off" };
    return { "-c:a", "aac", s.vbr ? "-q:a" : "-b:a", s.vbr ? String (2.0 - s.quality * 0.2, 1) : br, "-movflags", "+faststart" }; // FFmpeg's AAC scale runs from 0.1 to 2, best last
}

static String metaEscape (const String& v) { String o; for (auto p = v.getCharPointer(); ! p.isEmpty();) { const auto c = p.getAndAdvance(); if (c == '=' || c == ';' || c == '#' || c == '\\' || c == '\n') o << '\\'; if (c != '\r') o << String::charToString (c); } return o; }

/** FLAC picture block in base64, which is how Ogg files carry artwork. */
static String pictureBlock (const juce::File& jpg)
{
    juce::MemoryBlock d; jpg.loadFileAsData (d); int w = 0, h = 0; auto* b = static_cast<const juce::uint8*> (d.getData()); for (size_t i = 2; i + 9 < d.getSize() && b[i] == 0xff; i += 2u + (size_t) (b[i + 2] << 8 | b[i + 3])) if (b[i + 1] >= 0xc0 && b[i + 1] <= 0xc2) { h = b[i + 5] << 8 | b[i + 6]; w = b[i + 7] << 8 | b[i + 8]; break; }
    juce::MemoryOutputStream o; auto text = [&o] (const char* t) { o.writeIntBigEndian ((int) std::strlen (t)); o.write (t, std::strlen (t)); }; o.writeIntBigEndian (3); text ("image/jpeg"); text ("Cover"); for (int v : { w, h, 24, 0, (int) d.getSize() }) o.writeIntBigEndian (v); o.write (d.getData(), d.getSize()); return juce::Base64::toBase64 (o.getData(), o.getDataSize());
}

Encoded encode (const Source& src, int rate, const ExportSettings& s, const juce::File& out, const Job& job)
{
    const auto fit = fitted (s, rate); if (fit.sampleRate != s.sampleRate || (! format (s.format).lossy && fit.bitDepth != s.bitDepth)) throw std::runtime_error ((String (format (s.format).label) + " cannot store these settings").toStdString());
    const bool video = s.format == "mp4"; const juce::File cover (s.cover.isEmpty() ? String() : s.cover); if (video && ! cover.existsAsFile()) throw std::runtime_error ("Choose a cover image for the video"); if (s.cover.isNotEmpty() && ! cover.existsAsFile()) throw std::runtime_error (("Cover image not found: " + s.cover).toStdString());
    if (! out.getParentDirectory().isDirectory()) throw std::runtime_error ("The export folder does not exist"); const auto ffmpeg = toolPath ("ffmpeg"), id = newId(); std::vector<juce::File> temps; struct Clean { std::vector<juce::File>& f; ~Clean() { for (auto& x : f) x.deleteFile(); } } clean { temps };
    auto temp = [&] (const char* ext) { temps.push_back (Folders::cache ("bounces").getChildFile (id + ext)); return temps.back(); }; const int ch = s.channels; auto input = PcmFile::open (src); if (! input) throw std::runtime_error ("The rendered audio is missing");
    auto progressOf = [&job] (double lo, double hi, double length, const char* what) { return [&job, lo, hi, length, what] (const String& l) { if (l.startsWith ("out_time_us=")) job.update (lo + (hi - lo) * std::min (1.0, l.substring (12).getDoubleValue() / 1e6 / length), what); }; };
    const double secs = (double) src.frames / rate;
    if (s.sampleRate != rate)
    {
        const auto f = temp (".rate.f32"); runTool ({ ffmpeg, "-v", "error", "-nostdin", "-y", "-progress", "pipe:1", "-f", "f32le", "-ar", String (rate), "-ac", String (src.channels), "-i", src.path, "-af", "aresample=" + String (s.sampleRate) + ":resampler=soxr:precision=33", "-f", "f32le", f.getFullPathName() }, job, progressOf (0, 0.25, secs, "Converting sample rate"));
        input = PcmFile::open ({ f.getFullPathName(), f.getSize() / (4 * src.channels), src.channels }); if (! input) throw std::runtime_error ("Sample rate conversion failed");
    }
    // Quantising here, once, from floating point is what keeps the dither meaningful.
    Encoded r; const int bits = format (s.format).lossy ? 32 : s.bitDepth; const auto raw = temp (".raw");
    {
        auto o = raw.createOutputStream (1 << 20); if (! o) throw std::runtime_error ("Cannot write temporary files"); std::minstd_rand gen (0x7461); std::uniform_real_distribution<double> uni (0, 1); constexpr int B = 1 << 14; std::vector<float> L (B), R (B); std::vector<juce::int32> i32 (B * 2); std::vector<juce::int16> i16 (B * 2); std::vector<float> f32 (B * 2); const double full = std::ldexp (1.0, bits - 1);
        for (int64 at = 0; at < input->frames; at += B)
        {
            const int n = (int) std::min<int64> (B, input->frames - at); input->read (at, n, L.data(), R.data()); size_t k = 0;
            for (int i = 0; i < n; ++i) for (int c = 0; c < ch; ++c, ++k)
            {
                const float x = ch == 1 ? (L[(size_t) i] + R[(size_t) i]) * 0.5f : c ? R[(size_t) i] : L[(size_t) i]; r.clipped += std::abs (x) > 1.f; if (bits == 32) { f32[k] = x; continue; }
                double y = x * full; if (s.dither) y += uni (gen) - uni (gen); const double q = juce::jlimit (-full, full - 1, std::round (y)); if (bits == 16) i16[k] = (juce::int16) q; else i32[k] = (juce::int32) q * 256;
            }
            const bool ok = bits == 32 ? o->write (f32.data(), k * 4) : bits == 16 ? o->write (i16.data(), k * 2) : o->write (i32.data(), k * 4); if (! ok) throw std::runtime_error ("The disk is full or cannot be written"); if ((at & 0xfffff) == 0) job.update (0.25 + 0.15 * (double) at / (double) input->frames, "Preparing");
        }
    }
    juce::StringArray a { ffmpeg, "-v", "error", "-nostdin", "-y", "-progress", "pipe:1", "-stats_period", "0.2" }; const auto jpg = temp (".jpg"), meta = temp (".txt"); const bool art = s.cover.isNotEmpty() && s.format != "wav" && ! video;
    if (video) a.addArray ({ "-loop", "1", "-framerate", "10", "-i", cover.getFullPathName() });
    else if (art) { try { runTool ({ ffmpeg, "-v", "error", "-nostdin", "-y", "-i", cover.getFullPathName(), "-frames:v", "1", "-vf", "scale='min(1600,iw)':'min(1600,ih)':force_original_aspect_ratio=decrease", "-pix_fmt", "yuvj420p", "-q:v", "2", jpg.getFullPathName() }, job); } catch (const Cancelled&) { throw; } catch (...) { throw std::runtime_error ("The cover image could not be read"); } }
    String tags = ";FFMETADATA1\n"; for (auto& [k, v] : s.tags) if (v.isNotEmpty() && k.containsOnly ("abcdefghijklmnopqrstuvwxyz_")) tags << k << "=" << metaEscape (v) << "\n"; if (art && s.format == "opus") tags << "METADATA_BLOCK_PICTURE=" << metaEscape (pictureBlock (jpg)) << "\n"; meta.replaceWithText (tags, false, false, "\n");
    a.addArray ({ "-f", bits == 16 ? "s16le" : bits == 24 ? "s32le" : "f32le", "-ar", String (s.sampleRate), "-ac", String (ch), "-i", raw.getFullPathName(), "-f", "ffmetadata", "-i", meta.getFullPathName() }); const int audio = video ? 1 : 0, metaIn = audio + 1;
    if (art && s.format != "opus") a.addArray ({ "-i", jpg.getFullPathName(), "-map", "0:a", "-map", String (metaIn + 1) + ":v", "-c:v", "copy", "-disposition:v", "attached_pic", "-metadata:s:v", "title=Cover", "-metadata:s:v", "comment=Cover (front)" });
    else if (video) { const auto w = s.videoSize.upToFirstOccurrenceOf ("x", false, false), h = s.videoSize.fromFirstOccurrenceOf ("x", false, false); a.addArray ({ "-map", "0:v", "-map", "1:a", "-vf", "scale=" + w + ":" + h + ":force_original_aspect_ratio=decrease,pad=" + w + ":" + h + ":(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p", "-c:v", "libx264", "-preset", "veryfast", "-tune", "stillimage", "-crf", "18", "-t", String (secs, 6) }); }
    else a.addArray ({ "-map", "0:a" });
    a.addArray ({ "-map_metadata", String (metaIn) }); if (s.format == "opus") a.addArray ({ "-map_metadata:s:a", String (metaIn) + ":g" }); a.addArray (codecArgs (s)); const auto part = out.getSiblingFile (out.getFileNameWithoutExtension() + "." + id.substring (0, 6) + ".part" + out.getFileExtension()); temps.push_back (part); a.add (part.getFullPathName());
    runTool (a, job, progressOf (0.4, 0.98, secs, "Encoding")); if (! part.replaceFileIn (out)) throw std::runtime_error (("Could not write " + out.getFullPathName() + ". It may be open in another program.").toStdString());
    r.file = out; r.bytes = out.getSize(); r.info = probe (out).info; return r;
}

LoudnessReport measureFile (const juce::File& f, const Job& job)
{
    const auto info = probe (f).info; const int ch = std::min (2, info.channels); const auto temp = Folders::cache ("bounces").getChildFile (newId() + ".f32"); struct Clean { juce::File f; ~Clean() { f.deleteFile(); } } clean { temp };
    runTool ({ toolPath ("ffmpeg"), "-v", "error", "-nostdin", "-y", "-progress", "pipe:1", "-stats_period", "0.2", "-i", f.getFullPathName(), "-map", "0:a:0", "-vn", "-ac", String (ch), "-f", "f32le", "-c:a", "pcm_f32le", temp.getFullPathName() }, job);
    const auto pcm = PcmFile::open ({ temp.getFullPathName(), temp.getSize() / (4 * ch), ch }); if (! pcm) throw std::runtime_error (("Could not read " + f.getFileName() + " back").toStdString()); LoudnessMeter m (info.sampleRate); constexpr int B = 1 << 14; std::vector<float> L (B), R (B); const std::vector<float> none (B);
    for (int64 at = 0; at < pcm->frames; at += B) { const int n = (int) std::min<int64> (B, pcm->frames - at); pcm->read (at, n, L.data(), R.data()); m.process (L.data(), ch == 1 ? none.data() : R.data(), n); if ((at & 0xfffff) == 0) job.update ((double) at / (double) pcm->frames); } return m.report();
}
} // namespace yosegi
