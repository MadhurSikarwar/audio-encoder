#include "FxParts.h"
#include "Pcm.h"

namespace yosegi
{
namespace
{
/** Sine of a phase from 0 to 1, from a table. */
double sine (double p) { static const auto t = [] { std::array<float, 4097> a; for (size_t i = 0; i < a.size(); ++i) a[i] = (float) std::sin (2 * pi * (double) i / 4096); return a; }(); p = (p - std::floor (p)) * 4096; const auto i = (size_t) p; const double f = p - (double) i; return t[i] + (t[i + 1] - t[i]) * f; }
/** Rounds off the jump of a sawtooth over two samples, which keeps it from aliasing. */
double soften (double p, double d) { if (p < d) { p /= d; return p + p - p * p - 1; } if (p > 1 - d) { p = (p - 1) / d; return p * p + p + p + 1; } return 0; }
double saw (double p, double d) { return 2 * p - 1 - soften (p, d); }
double square (double p, double d) { double q = p + 0.5; if (q >= 1) q -= 1; return (p < 0.5 ? 1 : -1) + soften (p, d) - soften (q, d); }

/** Keeps track of keys, the pedal and which voice plays what. Voice needs start, stop, kill, busy and render. */
template <typename Voice> class Instrument : public Processor
{
public:
    explicit Instrument (double r) : sr (r) {}
    bool generates() const override { return true; }
    void midi (const MidiBlock& b) override { todo = &b; }
    void reset() override { for (auto& v : voices) v.kill(); pedal = false; bend = wheel = 0; level.snap(); }
    void process (float* L, float* R, int n, const float*, const float*) override
    {
        std::fill_n (L, n, 0.f); std::fill_n (R, n, 0.f); int at = 0; const auto* m = std::exchange (todo, nullptr);
        if (m) for (int i = 0; i < m->count; ++i) { const auto& e = m->events[(size_t) i]; const int to = juce::jlimit (at, n, e.offset); play (L + at, R + at, to - at); at = to; take (e); } play (L + at, R + at, n - at);
        const double d = level.step (n, sr); double g = level.cur; for (int i = 0; i < n; ++i) { g += d; L[i] = (float) (L[i] * g); R[i] = (float) (R[i] * g); } level.finish (d, g);
    }

protected:
    virtual void begin (Voice&, int pitch, double velocity) = 0;
    virtual void shape (Voice&) {}
    double sr, bend = 0, wheel = 0; Smooth level { 1 }; std::array<Voice, 24> voices; juce::int64 count = 0;

private:
    void play (float* L, float* R, int n) { if (n > 0) for (auto& v : voices) if (v.busy()) { shape (v); v.render (L, R, n); } }
    void take (const MidiMessage& e)
    {
        const int kind = e.status & 0xf0;
        if (kind == 0x90 && e.b > 0)
        {
            Voice* v = nullptr; for (auto& x : voices) if (! x.busy()) { v = &x; break; } if (! v) for (auto& x : voices) if (x.released && (! v || x.age < v->age)) v = &x; if (! v) for (auto& x : voices) if (! v || x.age < v->age) v = &x; if (! v) return;
            for (auto& x : voices) if (x.busy() && x.pitch == e.a && ! x.released) { x.stop(); x.released = true; } v->pitch = e.a; v->released = v->waiting = false; v->age = ++count; begin (*v, e.a, e.b / 127.0);
        }
        else if (kind == 0x80 || kind == 0x90) { for (auto& v : voices) if (v.busy() && v.pitch == e.a && ! v.released) { if (pedal) v.waiting = true; else { v.stop(); v.released = true; } } }
        else if (kind == 0xe0) bend = ((e.b << 7 | e.a) - 8192) / 8192.0 * 2;
        else if (kind == 0xb0 && e.a == 1) wheel = e.b / 127.0;
        else if (kind == 0xb0 && e.a == 64) { pedal = e.b >= 64; if (! pedal) for (auto& v : voices) if (v.waiting && ! v.released) { v.stop(); v.released = true; v.waiting = false; } }
        else if (kind == 0xb0 && e.a >= 120) for (auto& v : voices) v.kill();
    }
    const MidiBlock* todo = nullptr; bool pedal = false;
};

struct VoiceBase { int pitch = 0; bool released = false, waiting = false; juce::int64 age = 0; };

struct SynthVoice : VoiceBase
{
    enum Kind { electric, organ, pad, pluck, bass, lead, bells, drums };
    void start (int k, double rate, double hz, double velocity, double touch, double brightness, double attackMs, double releaseMs)
    {
        kind = k; sr = rate; base = hz; bright = brightness; gain = 1 - touch * (1 - std::pow (velocity, 1.7)); hard = 1 - touch * (1 - velocity); t = 0; env = 0; on = true; ended = false; for (auto& p : ph) p = 0; if (kind == pad || kind == lead) for (size_t i = 0; i < ph.size(); ++i) ph[i] = std::fmod (0.137 + 0.311 * (double) i, 1.0); s1 = s2 = q1 = q2 = 0;
        static const double slow[] { 2, 4, 350, 1, 3, 6, 1, 0 }; up = 1 / std::max (1.0, (slow[kind] + attackMs) / 1000 * sr); fall = std::exp (-1 / (releaseMs / 1000 / 4.6 * sr)); noise.setSeed (pitch * 977 + (int) age); pan = kind == electric || kind == bells || kind == pluck ? juce::jlimit (-0.35, 0.35, (pitch - 62) / 90.0) : 0;
        if (kind == pluck) { if (line.empty()) line.resize ((size_t) (rate / 15) + 4); blend = 0.5 + 0.42 * (0.35 + 0.65 * bright); len = juce::jlimit (4, (int) line.size() - 2, (int) std::ceil (sr / hz + 1 - blend)); frac = juce::jlimit (0.0, 1.0, len - sr / hz - (1 - blend)); /* reading ahead by a fraction, and averaging, both shorten the loop */ double low = 0; const double soft = 0.15 + 0.8 * bright * hard; for (int i = 0; i < len + 2; ++i) { low += (noise.nextDouble() * 2 - 1 - low) * soft; line[(size_t) i] = (float) low; } double top = 0.05, mean = 0; for (int i = 0; i < len; ++i) mean += line[(size_t) i]; mean /= len; for (int i = 0; i < len + 2; ++i) { line[(size_t) i] -= (float) mean; top = std::max (top, (double) std::abs (line[(size_t) i])); } for (int i = 0; i < len + 2; ++i) line[(size_t) i] /= (float) top; at = 0; last = 0; }
    }
    void stop() { if (kind != drums) on = false; } void kill() { ended = true; } bool busy() const { return ! ended; }
    void render (float* L, float* R, int n) { if (kind == drums) { drum (L, R, n); return; } const double f = base * bendBy; for (int i = 0; i < n && ! ended; ++i) { if (on) env = std::min (1.0, env + up); else if ((env *= fall) < 1e-4) { ended = true; break; } double l = 0, r = 0; tone (f, l, r); const double g = env * gain; L[i] += (float) (l * g * (1 - std::max (0.0, pan))); R[i] += (float) (r * g * (1 + std::min (0.0, pan))); t += 1 / sr; if (t > 60) ended = true; } }

    void tone (double f0, double& l, double& r)
    {
        const double wobble = vibrato > 0 ? 1 + vibrato * 0.012 * sine (t * 5.6) : 1, d = std::min (0.45, f0 * wobble / sr); auto step = [&] (size_t i, double ratio) { auto& p = ph[i]; p += d * ratio; if (p >= 1) p -= std::floor (p); return p; };
        switch (kind)
        {
            case electric: { const double body = std::exp (-t * (0.7 + f0 / 900)), tine = std::exp (-t * 9), x = sine (step (0, 1) + (0.10 + 0.32 * bright * hard) * body * sine (step (1, 1)) + 0.05 * hard * tine * sine (step (2, 14))); l = r = x * body * 0.42; const double sway = 0.25 * vibrato * sine (t * 4.8); l *= 1 + sway; r *= 1 - sway; if (body < 2e-4) ended = true; break; }
            case organ: { static const double ratio[] { 0.5, 1, 1.5, 2, 3, 4, 5, 6, 8 }, mild[] { 0.8, 1, 0.5, 0.55, 0.2, 0.1, 0, 0, 0 }, full[] { 0.8, 1, 0.8, 0.8, 0.6, 0.6, 0.45, 0.45, 0.6 }; double x = 0; for (size_t i = 0; i < 9; ++i) { const double v = mild[i] + (full[i] - mild[i]) * bright; const double p = step (i, ratio[i]); if (v > 0 && d * ratio[i] < 0.45) x += v * sine (p); } l = r = x * 0.085; if (t < 0.004) { const double c = (noise.nextDouble() - 0.5) * 0.12 * (1 - t / 0.004); l += c; r += c; } const double turn = sine (t * (vibrato > 0.5 ? 6.7 : 0.8)); l *= 1 + 0.12 * turn; r *= 1 - 0.12 * turn; break; }
            case pad: { double a = 0, b = 0; static const double tune[] { 1, 1.0032, 1.0058, 0.9968, 0.9942, 0.5 }; for (size_t i = 0; i < 6; ++i) { const double w = d * tune[i], x = saw (step (i, tune[i]), w); if (i & 1) a += x; else b += x; } const double c = 260 + 3800 * bright * bright + 900 * hard * std::min (1.0, t / 0.9); l = filter (a, c, 0.8, s1, s2) * 0.10; r = filter (b, c, 0.8, q1, q2) * 0.10; break; }
            case pluck: { const auto k = (size_t) at, k1 = (size_t) ((at + 1) % len), k2 = (size_t) ((at + 2) % len); const double a = line[k] + (line[k1] - line[k]) * frac, b = line[k1] + (line[k2] - line[k1]) * frac, y = (a * blend + b * (1 - blend)) * std::exp (-6.9 / (f0 * (1.6 + 420 / f0))); l = r = a * 0.45; line[k] = (float) y; at = (int) k1; if (t > 0.2 && std::abs (y) < 1e-5 && std::abs (last) < 1e-5) ended = true; last = y; break; }
            case bass: { const double body = 0.35 + 0.65 * std::exp (-t * 3), x = saw (step (0, 1), d) * 0.6 + square (step (1, 1), d) * 0.3 + sine (step (2, 1)) * 0.5, c = f0 * 1.5 + (300 + 4200 * bright) * hard * std::exp (-t * 7) + 350 * bright; l = r = filter (x, c, 0.62, s1, s2) * body * 0.42; break; }
            case lead: { const double x = saw (step (0, 1.003), d * 1.003) + saw (step (1, 0.997), d * 0.997) + 0.5 * square (step (2, 0.5), d * 0.5), c = 700 + 7000 * bright * (0.5 + 0.5 * hard); l = r = filter (x, c, 0.7, s1, s2) * 0.16; break; }
            case bells: { const double body = std::exp (-t * (0.9 + f0 / 2500)), x = sine (step (0, 1) + (0.12 + 0.35 * bright * hard) * std::exp (-t * 1.6) * sine (step (1, 3.53))) + 0.35 * sine (step (2, 2.01) + 0.2 * std::exp (-t * 3) * sine (step (3, 7.1))) * std::exp (-t * 2); l = r = x * body * 0.30; if (body < 2e-4) ended = true; break; }
            default: break;
        }
    }
    /** Two-pole low-pass that stays stable while its cutoff moves. */
    double filter (double x, double hz, double damp, double& a, double& b) const { const double g = std::tan (pi * std::min (hz, sr * 0.44) / sr), k = 2 * damp, v = (x - (k + g) * a - b) / (1 + g * (k + g)), y = g * v + a; a = g * v + y; const double z = g * y + b; b = g * y + z; return z; }

    void drum (float* L, float* R, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const double w = noise.nextDouble() * 2 - 1; double x = 0, side = 0, over = 0; auto swept = [&] (double from, double to, double speed) { return sine (to * t + (from - to) / speed * (1 - std::exp (-t * speed))); }; auto hiss = [&] (double cut) { s1 += (w - s1) * std::min (1.0, 2 * pi * cut / sr); return w - s1; }; auto metal = [&] { double m = 0; static const double f[] { 2091, 3017, 4151, 5389, 6173, 7907 }; for (size_t k = 0; k < 6; ++k) { ph[k] += f[k] / sr; if (ph[k] >= 1) ph[k] -= 1; m += ph[k] < 0.5 ? 1 : -1; } return m / 6; };
            switch (pitch)
            {
                case 35: case 36: x = swept (190, 47, 32) * std::exp (-t * 7) * 0.9 + w * std::exp (-t * 350) * 0.25 * bright; over = 0.9; break;
                case 38: case 40: x = (sine (t * 186) * 0.5 + sine (t * 331) * 0.25) * std::exp (-t * 22) + hiss (1400) * std::exp (-t * 17) * (0.35 + 0.3 * bright); over = 0.5; break;
                case 37: x = (sine (t * 1720) * 0.5 + sine (t * 860) * 0.4) * std::exp (-t * 75); over = 0.15; break;
                case 39: x = hiss (900) * (t < 0.03 ? std::exp (-std::fmod (t, 0.010) * 330) : std::exp (-(t - 0.03) * 28)) * 0.6; over = 0.4; break;
                case 42: case 44: x = (hiss (7000) * 0.5 + metal() * 0.18) * std::exp (-t * 55); side = 0.2; over = 0.2; break;
                case 46: x = (hiss (6500) * 0.45 + metal() * 0.18) * std::exp (-t * 7); side = 0.2; over = 1.2; break;
                case 49: case 57: case 52: case 55: x = (hiss (4200) * 0.5 + metal() * 0.12) * std::exp (-t * 2.2) * std::min (1.0, t * 300); side = pitch == 49 ? -0.3 : 0.3; over = 3.5; break;
                case 51: case 53: case 59: x = metal() * 0.22 * std::exp (-t * 3) + sine (t * 5320) * 0.12 * std::exp (-t * 9) + hiss (8000) * 0.1 * std::exp (-t * 4); side = 0.3; over = 2.5; break;
                case 54: case 69: case 70: x = hiss (7500) * 0.5 * std::exp (-t * 30); side = -0.2; over = 0.3; break;
                case 56: x = (std::copysign (0.22, sine (t * 562)) + std::copysign (0.22, sine (t * 845))) * std::exp (-t * 13); over = 0.6; break;
                default: { const double f = pitch < 60 ? 58 * std::pow (2, (pitch - 41) / 9.0) : 175 * std::pow (2, (pitch - 60) / 12.0); x = swept (f * 1.7, f, 26) * std::exp (-t * (pitch < 60 ? 6.5 : 11)) * 0.75 + w * std::exp (-t * 260) * 0.1; side = juce::jlimit (-0.4, 0.4, (pitch - 47) / 25.0); over = 1.2; }
            }
            const double g = gain * 0.75 * (t > over * 0.9 ? std::max (0.0, 1 - (t - over * 0.9) / (over * 0.1)) : 1); L[i] += (float) (x * g * (1 - std::max (0.0, side))); R[i] += (float) (x * g * (1 + std::min (0.0, side))); t += 1 / sr; if (t >= over) { ended = true; return; }
        }
    }
    int kind = 0, len = 100, at = 0; double sr = 48000, base = 440, bendBy = 1, vibrato = 0, bright = 0.5, gain = 1, hard = 1, t = 0, env = 0, up = 1, fall = 0.99, pan = 0, frac = 0, blend = 0.8, last = 0, s1 = 0, s2 = 0, q1 = 0, q2 = 0; bool on = false, ended = true; std::array<double, 9> ph {}; std::vector<float> line; juce::Random noise;
};

class Synth final : public Instrument<SynthVoice>
{
public:
    explicit Synth (double r) : Instrument (r) { for (auto& v : voices) v.line.resize ((size_t) (r / 15) + 4); }
    void update (const FxParams& x) override { p = x.p; level.target = dbToGain (p[7]); }

private:
    void begin (SynthVoice& v, int pitch, double velocity) override
    {
        const int kind = juce::jlimit (0, 7, juce::roundToInt (p[0])); if (kind == SynthVoice::drums && (pitch == 42 || pitch == 44 || pitch == 46)) for (auto& o : voices) if (&o != &v && o.busy() && o.kind == SynthVoice::drums && (o.pitch == 42 || o.pitch == 44 || o.pitch == 46)) o.kill(); // closing the hi-hat stops it
        v.start (kind, sr, 440 * std::pow (2, (pitch - 69 + p[6] / 100) / 12), velocity, p[5] / 100, p[1] / 100, p[2], p[3]);
    }
    void shape (SynthVoice& v) override { v.bendBy = std::pow (2, bend / 12); v.vibrato = std::min (1.0, p[4] / 100 + wheel); v.bright = p[1] / 100; }
    std::array<double, 12> p {};
};

struct SampleVoice : VoiceBase
{
    void stop() { on = mode == 1; } void kill() { data = nullptr; } bool busy() const { return data != nullptr; }
    void render (float* L, float* R, int n)
    {
        const auto frames = (int64) (data->size() / 2); auto read = [&] (int64 i, int c) { if (mode == 2 && i >= frames) i = first + (i - first) % std::max<int64> (1, frames - first); return i < 0 || i >= frames ? 0.f : (*data)[(size_t) (i * 2 + c)]; };
        for (int i = 0; i < n; ++i)
        {
            if (on) env = std::min (1.0, env + up); else if ((env *= fall) < 1e-4) { kill(); return; } if (pos >= (double) frames) { if (mode == 2) pos -= (double) (frames - first); else { kill(); return; } }
            const auto k = (int64) pos; const double f = pos - (double) k; double out[2]; for (int c = 0; c < 2; ++c) { const double a = read (k - 1, c), x = read (k, c), y = read (k + 1, c), z = read (k + 2, c); out[c] = ((((z - a) / 2 + 1.5 * (x - y)) * f + a - 2.5 * x + 2 * y - z / 2) * f + (y - a) / 2) * f + x; }
            const double left = mode == 2 ? 1 : std::min (1.0, ((double) frames - pos) / step / 64), g = env * gain * left; L[i] += (float) (out[0] * g); R[i] += (float) (out[1] * g); pos += step * bendBy;
        }
    }
    const std::vector<float>* data = nullptr; int mode = 0; int64 first = 0; double pos = 0, step = 1, bendBy = 1, gain = 1, env = 0, up = 1, fall = 0.99; bool on = false;
};
class Sampler final : public Instrument<SampleVoice>
{
public:
    using Instrument::Instrument;
    void update (const FxParams& x) override { p = x.p; level.target = dbToGain (p[7]); if (x.sample != sound) { for (auto& v : voices) v.kill(); sound = x.sample; } }

private:
    void begin (SampleVoice& v, int pitch, double velocity) override
    {
        if (! sound || sound->size() < 8) { v.kill(); return; } v.data = sound.get(); v.mode = juce::roundToInt (p[1]); v.first = (int64) (p[2] / 100 * (double) (sound->size() / 2 - 2)); v.pos = (double) v.first; v.step = std::pow (2, (pitch - p[0] + p[6] / 100) / 12); v.gain = 1 - p[5] / 100 * (1 - std::pow (velocity, 1.7)); v.env = 0; v.on = true; v.up = 1 / std::max (1.0, p[3] / 1000 * sr); v.fall = std::exp (-1 / (p[4] / 1000 / 4.6 * sr));
    }
    void shape (SampleVoice& v) override { v.bendBy = std::pow (2, bend / 12); }
    std::shared_ptr<const std::vector<float>> sound; std::array<double, 12> p {};
};
} // namespace

std::unique_ptr<Processor> makeSynth (double sr) { return std::make_unique<Synth> (sr); }
std::unique_ptr<Processor> makeSampler (double sr) { return std::make_unique<Sampler> (sr); }
std::shared_ptr<const std::vector<float>> sampleFor (const Source& s)
{
    if (s.frames <= 0) return nullptr; static juce::CriticalSection lock; static std::vector<std::pair<String, std::shared_ptr<const std::vector<float>>>> kept; const juce::ScopedLock sl (lock); for (auto& k : kept) if (k.first == s.path) return k.second;
    const auto f = PcmFile::open (s); if (! f) return nullptr; const int n = (int) std::min<int64> (s.frames, 48000 * 120); std::vector<float> l ((size_t) n), r ((size_t) n); f->read (0, n, l.data(), r.data()); auto v = std::make_shared<std::vector<float>> ((size_t) n * 2); for (size_t i = 0; i < (size_t) n; ++i) { (*v)[i * 2] = l[i]; (*v)[i * 2 + 1] = r[i]; } kept.emplace_back (s.path, v); if (kept.size() > 24) kept.erase (kept.begin()); return v;
}
} // namespace yosegi
