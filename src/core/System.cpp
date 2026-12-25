#include "System.h"
#include <windows.h>

namespace yosegi
{
/** Quotes one argument the way Windows programs take their command line apart again. */
static juce::String quoted (const juce::String& a)
{
    if (a.isNotEmpty() && ! a.containsAnyOf (" \t\"")) return a; juce::String o ("\""); int slashes = 0;
    for (auto p = a.getCharPointer(); ! p.isEmpty();) { const auto c = p.getAndAdvance(); if (c == '\\') { ++slashes; o << '\\'; continue; } if (c == '"') o << juce::String::repeatedString ("\\", slashes + 1); slashes = 0; o << juce::String::charToString (c); }
    return o + juce::String::repeatedString ("\\", slashes) + "\"";
}

Process::Process (const juce::StringArray& args)
{
    SECURITY_ATTRIBUTES open { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE }; HANDLE in = nullptr, out = nullptr; if (! CreatePipe (&in, &out, &open, 0)) return; SetHandleInformation (in, HANDLE_FLAG_INHERIT, 0);
    juce::StringArray q; for (auto& a : args) q.add (quoted (a)); const auto line = q.joinIntoString (" "); std::vector<wchar_t> text (line.toWideCharPointer(), line.toWideCharPointer() + wcslen (line.toWideCharPointer()) + 1);
    STARTUPINFOW s {}; s.cb = sizeof (s); s.dwFlags = STARTF_USESTDHANDLES; s.hStdOutput = s.hStdError = out; PROCESS_INFORMATION p {}; const bool ok = CreateProcessW (nullptr, text.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, nullptr, nullptr, &s, &p) != FALSE;
    CloseHandle (out); if (! ok) { CloseHandle (in); return; } CloseHandle (p.hThread); process = p.hProcess; pipe = in;
}
Process::~Process() { if (! process) return; if (WaitForSingleObject (process, 0) != WAIT_OBJECT_0) kill(); CloseHandle (pipe); CloseHandle (process); }

int Process::read (char* to, int size, int ms)
{
    for (const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;;)
    {
        // Asking first whether it has ended means that what it wrote last is still seen.
        const bool over = WaitForSingleObject (process, 0) == WAIT_OBJECT_0; DWORD there = 0, got = 0; if (! PeekNamedPipe (pipe, nullptr, 0, nullptr, &there, nullptr)) return -1;
        if (there > 0) return ReadFile (pipe, to, std::min (there, (DWORD) size), &got, nullptr) ? (int) got : -1;
        if (over) return -1; if (juce::Time::getMillisecondCounter() >= end) return 0; WaitForSingleObject (process, 5);
    }
}
void Process::hold (bool on)
{
    // Windows has no documented call that holds a whole program. This one has been there since XP, and debuggers rely on it.
    using Call = LONG (NTAPI*) (HANDLE); static const auto find = [] (const char* n) { return reinterpret_cast<Call> (reinterpret_cast<void*> (GetProcAddress (GetModuleHandleW (L"ntdll.dll"), n))); }; static const Call stop = find ("NtSuspendProcess"), go = find ("NtResumeProcess");
    if (on == held || ! stop || ! go) return; held = on; (on ? stop : go) (process);
}
void Process::kill() { TerminateProcess (process, 1); WaitForSingleObject (process, 5000); }
juce::uint32 Process::exitCode (int ms) { DWORD code = 1; if (WaitForSingleObject (process, (DWORD) ms) != WAIT_OBJECT_0) return 1; GetExitCodeProcess (process, &code); return code; }

bool moveToNew (const juce::File& from, const juce::File& to) { return MoveFileExW (from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer(), MOVEFILE_WRITE_THROUGH) != FALSE; }
} // namespace yosegi
