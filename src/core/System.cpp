#include "System.h"
#include <set>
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
    // A name without a folder would be looked for in the current folder too, which may be one that somebody was sent.
    if (args.isEmpty() || ! juce::File::isAbsolutePath (args[0]) || ! juce::File (args[0]).existsAsFile()) return; const auto program = juce::File (args[0]);
    SECURITY_ATTRIBUTES open { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE }; HANDLE in = nullptr, out = nullptr; if (! CreatePipe (&in, &out, &open, 0)) return; SetHandleInformation (in, HANDLE_FLAG_INHERIT, 0); HANDLE none = CreateFileW (L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &open, OPEN_EXISTING, 0, nullptr);
    juce::StringArray q; for (auto& a : args) q.add (quoted (a)); const auto line = q.joinIntoString (" "); std::vector<wchar_t> text (line.toWideCharPointer(), line.toWideCharPointer() + wcslen (line.toWideCharPointer()) + 1);
    // The program gets these two handles and no others, so it cannot hold on to files or pipes that belong to something else.
    HANDLE given[] { out, none }; SIZE_T size = 0; InitializeProcThreadAttributeList (nullptr, 1, 0, &size); std::vector<char> room (size); auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST> (room.data()); bool ok = list != nullptr && InitializeProcThreadAttributeList (list, 1, 0, &size) != FALSE; const bool made = ok; ok = ok && UpdateProcThreadAttribute (list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, given, none == INVALID_HANDLE_VALUE ? sizeof (HANDLE) : sizeof (given), nullptr, nullptr);
    STARTUPINFOEXW s {}; s.StartupInfo.cb = sizeof (s); s.StartupInfo.dwFlags = STARTF_USESTDHANDLES; s.StartupInfo.hStdInput = none == INVALID_HANDLE_VALUE ? nullptr : none; s.StartupInfo.hStdOutput = s.StartupInfo.hStdError = out; s.lpAttributeList = list; PROCESS_INFORMATION p {};
    // It belongs to a group from its first moment. What it starts belongs there too, is held with it, and ends with it, even when Yosegi itself is ended.
    group = CreateJobObjectW (nullptr, nullptr); if (group) { JOBOBJECT_EXTENDED_LIMIT_INFORMATION l {}; l.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE; SetInformationJobObject (group, JobObjectExtendedLimitInformation, &l, sizeof (l)); }
    ok = ok && CreateProcessW (program.getFullPathName().toWideCharPointer(), text.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, program.getParentDirectory().getFullPathName().toWideCharPointer(), &s.StartupInfo, &p) != FALSE;
    if (made) DeleteProcThreadAttributeList (list); CloseHandle (out); if (none != INVALID_HANDLE_VALUE) CloseHandle (none); if (! ok) { CloseHandle (in); return; }
    if (group && ! AssignProcessToJobObject (group, p.hProcess)) { CloseHandle (group); group = nullptr; } ResumeThread (p.hThread); CloseHandle (p.hThread); process = p.hProcess; pipe = in;
}
Process::~Process() { if (process) { kill(); CloseHandle (pipe); CloseHandle (process); } if (group) CloseHandle (group); }

int Process::read (char* to, int size, int ms)
{
    for (const auto start = juce::Time::getMillisecondCounter();;)
    {
        // Asking first whether it has ended means that what it wrote last is still seen.
        const bool over = WaitForSingleObject (process, 0) == WAIT_OBJECT_0; DWORD there = 0, got = 0; if (! PeekNamedPipe (pipe, nullptr, 0, nullptr, &there, nullptr)) return -1;
        if (there > 0) return ReadFile (pipe, to, std::min (there, (DWORD) size), &got, nullptr) ? (int) got : -1;
        if (over) return -1; if (juce::Time::getMillisecondCounter() - start >= (juce::uint32) ms) return 0; WaitForSingleObject (process, 5);
    }
}
/** The programs in a group, the one that began it first. */
static std::vector<DWORD> membersOf (HANDLE group)
{
    std::vector<ULONG_PTR> room (2 + 1024); auto* l = reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*> (room.data()); std::vector<DWORD> r; if (QueryInformationJobObject (group, JobObjectBasicProcessIdList, l, (DWORD) (room.size() * sizeof (ULONG_PTR)), nullptr)) for (DWORD i = 0; i < l->NumberOfProcessIdsInList; ++i) r.push_back ((DWORD) l->ProcessIdList[i]); return r;
}
void Process::hold (bool on)
{
    // Windows has no documented call that holds a whole program. This one has been there since XP, and debuggers rely on it.
    using Call = LONG (NTAPI*) (HANDLE); static const auto find = [] (const char* n) { const auto dll = GetModuleHandleW (L"ntdll.dll"); return dll ? reinterpret_cast<Call> (reinterpret_cast<void*> (GetProcAddress (dll, n))) : nullptr; }; static const Call stop = find ("NtSuspendProcess"), go = find ("NtResumeProcess");
    if (on == ! held.empty() || ! process || ! stop || ! go) return; if (! on) { for (auto* h : held) { go (h); CloseHandle (h); } held.clear(); return; }
    // Python for one is started by a small program that only waits for the real one. While some are being held, another may still have started one more, so this looks again until there is nobody new.
    std::set<DWORD> done; for (bool more = true; more;) { more = false; for (DWORD id : group ? membersOf (group) : std::vector<DWORD> { GetProcessId (process) }) if (done.insert (id).second) if (HANDLE h = OpenProcess (PROCESS_SUSPEND_RESUME, FALSE, id)) { stop (h); held.push_back (h); more = true; } }
}
int Process::members() const { return group ? (int) membersOf (group).size() : 0; }
void Process::kill()
{
    if (! process) return; if (group) TerminateJobObject (group, 1); else if (WaitForSingleObject (process, 0) != WAIT_OBJECT_0) TerminateProcess (process, 1); for (auto* h : held) CloseHandle (h); held.clear(); WaitForSingleObject (process, 5000);
    for (int i = 0; group && i < 1000 && ! membersOf (group).empty(); ++i) Sleep (5);
}
juce::uint32 Process::exitCode (int ms) { DWORD code = 1; if (WaitForSingleObject (process, (DWORD) ms) != WAIT_OBJECT_0) return 1; GetExitCodeProcess (process, &code); return code; }

bool moveToNew (const juce::File& from, const juce::File& to) { return MoveFileExW (from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer(), MOVEFILE_WRITE_THROUGH) != FALSE; }
juce::uint32 lastFileError() { return GetLastError(); }
juce::uint32 moveOver (const juce::File& from, const juce::File& to, int tries)
{
    const auto a = from.getFullPathName(), b = to.getFullPathName(); juce::uint32 e = 0;
    for (int i = 0; i < std::max (1, tries); ++i)
    {
        // ReplaceFile keeps who may read the file and when it was made. Not every network drive knows it, and there has to be a file already.
        if (i > 0) Sleep (100); juce::uint32 first = 0; if (to.existsAsFile()) { if (ReplaceFileW (b.toWideCharPointer(), a.toWideCharPointer(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return 0; first = GetLastError(); }
        if (MoveFileExW (a.toWideCharPointer(), b.toWideCharPointer(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 0; e = GetLastError(); if (first == ERROR_SHARING_VIOLATION) e = first; /* moving only says that it is not allowed */ if (! from.existsAsFile()) break;
    }
    return e ? e : 1;
}
juce::File moveToFree (const juce::File& from, const juce::File& folder, const juce::String& name, const juce::String& ext)
{
    // Looking first and writing then would leave a moment in which somebody else can take the name.
    for (int i = 1; i < 10000; ++i) { const auto to = folder.getChildFile (name + (i > 1 ? " (" + juce::String (i) + ")" : juce::String()) + ext); if (moveToNew (from, to)) return to; const auto e = GetLastError(); if (e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS && ! to.exists()) { SetLastError (e); break; } } return {};
}
juce::String fileProblem (juce::uint32 e)
{
    switch (e)
    {
        case ERROR_DISK_FULL: case ERROR_HANDLE_DISK_FULL: case ERROR_DISK_QUOTA_EXCEEDED: return "The disk is full"; case ERROR_SHARING_VIOLATION: case ERROR_LOCK_VIOLATION: case ERROR_USER_MAPPED_FILE: return "Another program is using the file";
        case ERROR_ACCESS_DENIED: return "Windows does not allow writing there, or the file is read-only"; case ERROR_WRITE_PROTECT: return "The disk is write-protected"; case ERROR_PATH_NOT_FOUND: case ERROR_FILE_NOT_FOUND: case ERROR_INVALID_DRIVE: case ERROR_NOT_READY: return "The folder is not there"; case ERROR_FILENAME_EXCED_RANGE: return "The name is too long"; case ERROR_INVALID_NAME: return "Windows does not allow this name";
        case ERROR_BAD_NETPATH: case ERROR_BAD_NET_NAME: case ERROR_NETNAME_DELETED: case ERROR_NETWORK_UNREACHABLE: case ERROR_UNEXP_NET_ERR: return "The network drive does not answer"; default: break;
    }
    if (e >= 358 && e <= 404) return "The cloud folder does not let go of the file"; /* ERROR_CLOUD_FILE_... */ return e > 1 ? "Windows reports error " + juce::String ((int) e) : juce::String ("The file could not be written");
}
} // namespace yosegi
