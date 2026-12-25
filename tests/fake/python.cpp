// Stands in for Python when the tests separate a song. It takes the same arguments and leaves the same files, and YOSEGI_FAKE says what goes wrong.
#include <windows.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

int wmain (int argc, wchar_t** argv)
{
    auto env = [] (const wchar_t* n) { wchar_t b[2000] {}; GetEnvironmentVariableW (n, b, 2000); return std::wstring (b); }; const auto how = env (L"YOSEGI_FAKE"); for (int i = 1; i < argc; ++i) if (std::wstring (argv[i]) == L"-c") { printf ("gpu=\n"); return 0; } /* whether everything is installed */ if (argc < 10) return 2;
    if (const auto log = env (L"YOSEGI_FAKE_LOG"); ! log.empty()) std::wofstream (std::filesystem::path (log), std::ios::app) << argv[argc - 4] << L"\n";
    const std::filesystem::path in = argv[argc - 7], out = argv[argc - 1]; const int channels = _wtoi (argv[argc - 6]); std::ifstream f (in, std::ios::binary); std::vector<char> raw ((std::istreambuf_iterator<char> (f)), {}); const auto* x = reinterpret_cast<const float*> (raw.data()); const size_t frames = raw.size() / 4 / (size_t) channels;
    printf ("@{\"device\": \"cpu\", \"weights\": \"fake\"}\n@{\"progress\": 0.5, \"message\": \"Separating on CPU\"}\n"); fflush (stdout); Sleep (how == L"slow" ? 20000 : 150); if (how == L"crash") { std::ofstream (out / "drums.f32") << "half"; printf ("The model went wrong\n"); return 1; }
    float gain = 0.1f; for (auto* n : { "drums", "bass", "other", "vocals" }) { std::vector<float> y (frames * 2); for (size_t i = 0; i < y.size(); ++i) y[i] = gain * x[i / 2 * (size_t) channels + (channels > 1 ? i % 2 : 0)]; gain += 0.1f; if (how == L"short") y.pop_back(); std::ofstream o (out / (std::string (n) + ".f32"), std::ios::binary); o.write (reinterpret_cast<const char*> (y.data()), (std::streamsize) (y.size() * 4)); }
    std::ofstream (out / "input.tmp") << "left over"; return 0;
}
