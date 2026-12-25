#include "Helpers.h"
#include "core/Automation.h"
#include "core/Media.h"

using namespace yosegi;
using namespace yosegi::test;
using juce::File;

/** Projects and caches as somebody might send them, by accident or on purpose. */
namespace
{
void that (bool ok, const char* what, const String& info, int line) { yosegi::test::check (ok, what, __FILE__, line, info.toStdString()); }
}

TEST ("untrusted: sound files that are not what the project says")
{
    const auto s = makeSource (1000, 2, [] (int64 i, int c) { return (float) i + 0.25f * (float) c; }); float L[64], R[64]; auto quiet = [&] (int n) { for (int i = 0; i < n; ++i) if (L[i] != 0 || R[i] != 0) return false; return true; };
    // Products that wrap around to something small must not pass for the size of the file.
    for (int64 n : { (int64) 1 << 61, ((int64) 1 << 61) + 1, (int64) 1 << 62, std::numeric_limits<int64>::max(), (int64) -1, (int64) 0, (int64) 1001 }) { auto q = s; q.frames = n; that (! PcmFile::open (q) && ! present (q), "too many frames", String (n), __LINE__); } for (int ch : { 0, -1, -2, 65, std::numeric_limits<int>::max(), std::numeric_limits<int>::min() }) { auto q = s; q.channels = ch; that (! PcmFile::open (q) && ! present (q), "channels", String (ch), __LINE__); }
    const auto f = PcmFile::open (s); for (int64 at : { std::numeric_limits<int64>::min(), std::numeric_limits<int64>::min() + 5, (int64) -64, (int64) 1000, (int64) 1 << 62, std::numeric_limits<int64>::max() - 10, std::numeric_limits<int64>::max() }) { std::fill_n (L, 64, 7.f); std::fill_n (R, 64, 7.f); f->read (at, 64, L, R); that (quiet (64), "silence outside the file", String (at), __LINE__); f->touch (at, 64); f->touch (0, at); } f->read (-3, 6, L, R); CHECK (L[2] == 0 && L[3] == 0 && L[4] == 1 && R[5] == 2.25f); f->read (998, 6, L, R); CHECK (L[1] == 999 && L[2] == 0 && R[5] == 0); f->read (0, 0, L, R); f->read (0, -5, L, R);
    // The same file with another number of channels is another recording.
    auto mono = s; mono.channels = 1; mono.frames = 2000; const auto g = PcmFile::open (mono); CHECK (g && g->channels == 1 && g->frames == 2000 && f->channels == 2); g->read (1, 1, L, R); CHECK (L[0] == 0.25f && R[0] == 0.25f);
    // Numbers that are none would spread through every filter they reach.
    const auto odd = makeSource (100, 1, [] (int64 i, int) { return i == 10 ? NAN : i == 11 ? INFINITY : i == 12 ? -INFINITY : 0.5f; }); PcmFile::open (odd)->read (8, 8, L, R); bool fine = true; for (int i = 0; i < 8; ++i) fine &= std::isfinite (L[i]) && std::isfinite (R[i]); CHECK (fine && L[0] == 0.5f && L[7] == 0.5f);
}
