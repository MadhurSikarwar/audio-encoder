/** How long a block of sound takes to another process and back, the way docs/PLUGINS.md plans it: shared memory, two events, and both ends in the class that Windows keeps for sound.
    cl /std:c++20 /O2 /EHsc plugin-roundtrip.cpp avrt.lib
    plugin-roundtrip [SECONDS] [BUSY THREADS]   prints milliseconds for blocks of 128 frames, one every 2.67 ms, as at 48 kHz. */
#define NOMINMAX
#include <windows.h>
#include <avrt.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

struct Shared { float in[2][128], out[2][128]; std::atomic<unsigned> asked, done; };
static void forSound() { DWORD i = 0; if (HANDLE h = AvSetMmThreadCharacteristicsW (L"Pro Audio", &i)) AvSetMmThreadPriority (h, AVRT_PRIORITY_CRITICAL); }

int main (int argc, char** argv)
{
    if (argc > 1 && std::string (argv[1]) == "child")
    {
        const auto handle = [&] (int i) { return reinterpret_cast<HANDLE> (static_cast<uintptr_t> (std::strtoull (argv[i], nullptr, 10))); };
        auto* s = static_cast<Shared*> (MapViewOfFile (handle (2), FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared))); if (s == nullptr) return 1; forSound();
        while (WaitForSingleObject (handle (3), 2000) == WAIT_OBJECT_0) { for (int c = 0; c < 2; ++c) for (int i = 0; i < 128; ++i) s->out[c][i] = s->in[c][i] * 0.5f; s->done.store (s->asked.load (std::memory_order_acquire), std::memory_order_release); SetEvent (handle (4)); }
        return 0;
    }
    const double seconds = argc > 1 ? std::atof (argv[1]) : 15; const int busy = argc > 2 ? std::atoi (argv[2]) : 0;
    SECURITY_ATTRIBUTES sa { sizeof (sa), nullptr, TRUE }; HANDLE map = CreateFileMappingW (INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof (Shared), nullptr), go = CreateEventW (&sa, FALSE, FALSE, nullptr), back = CreateEventW (&sa, FALSE, FALSE, nullptr); auto* s = static_cast<Shared*> (MapViewOfFile (map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof (Shared)));
    char me[MAX_PATH]; GetModuleFileNameA (nullptr, me, MAX_PATH); auto n = [] (HANDLE h) { return std::to_string (reinterpret_cast<uintptr_t> (h)); }; std::string cmd = "\"" + std::string (me) + "\" child " + n (map) + " " + n (go) + " " + n (back); STARTUPINFOA si { sizeof (si) }; PROCESS_INFORMATION pi {}; if (! CreateProcessA (nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return 1;
    std::atomic<bool> stop { false }; std::vector<std::thread> load; for (int i = 0; i < busy; ++i) load.emplace_back ([&] { volatile double x = 1; while (! stop) x = x * 1.0000001 + 1e-9; });
    std::vector<double> ms; int late = 0;
    std::thread sound ([&]
    {
        forSound(); LARGE_INTEGER f, a, b; QueryPerformanceFrequency (&f); HANDLE timer = CreateWaitableTimerExW (nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS); Sleep (200); // the other one is still starting
        for (int k = 0; k < (int) (seconds / 0.002667); ++k)
        {
            LARGE_INTEGER due; due.QuadPart = -26670; SetWaitableTimer (timer, &due, 0, nullptr, nullptr, FALSE); WaitForSingleObject (timer, 100);
            QueryPerformanceCounter (&a); for (int i = 0; i < 128; ++i) s->in[0][i] = s->in[1][i] = (float) k; s->asked.store ((unsigned) k + 1, std::memory_order_release); SetEvent (go); if (WaitForSingleObject (back, 1000) != WAIT_OBJECT_0 || s->out[1][127] != (float) k * 0.5f) { ++late; continue; } QueryPerformanceCounter (&b); ms.push_back ((double) (b.QuadPart - a.QuadPart) * 1000 / (double) f.QuadPart);
        }
    });
    sound.join(); stop = true; for (auto& t : load) t.join(); TerminateProcess (pi.hProcess, 0); if (ms.empty()) return 1; std::sort (ms.begin(), ms.end()); auto at = [&] (double q) { return ms[(size_t) (q * (double) (ms.size() - 1))]; };
    std::printf ("%zu blocks, %d busy threads: median %.4f, 99%% %.4f, 99.9%% %.4f, 99.99%% %.4f, longest %.3f ms, lost %d\n", ms.size(), busy, at (0.5), at (0.99), at (0.999), at (0.9999), ms.back(), late); return 0;
}
