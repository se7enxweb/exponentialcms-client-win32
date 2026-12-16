#!/usr/bin/env bash
# Checks that the legacy programs import nothing Windows XP lacks: scripts/check-xp-imports.sh <exe>...
# Lists every imported function (objdump of MinGW-w64) and fails on functions that came with Vista or later.
# Also names the ones Windows 2000 lacks, as a warning only (Windows 2000 is not a tested target).
set -euo pipefail
objdump=${OBJDUMP:-i686-w64-mingw32-objdump}
vista='GetTickCount64|InitializeSRWLock|AcquireSRWLock|ReleaseSRWLock|TryAcquireSRWLock|InitializeConditionVariable|SleepConditionVariable|WakeConditionVariable|WakeAllConditionVariable|InitOnce|GetFileInformationByHandleEx|SetFileInformationByHandle|CreateSymbolicLink|GetSystemTimePreciseAsFileTime|inet_pton|inet_ntop|InetPton|InetNtop|BCrypt|FlsAlloc|FlsGetValue|FlsSetValue|FlsFree|GetFinalPathNameByHandle|CompareStringEx|LCIDToLocaleName|LocaleNameToLCID|GetLocaleInfoEx|GetUserDefaultLocaleName|CancelIoEx|GetQueuedCompletionStatusEx|CreateEventEx|CreateMutexEx|CreateSemaphoreEx|WSAPoll|if_nametoindex|GetErrorMode|_gmtime64_s|_localtime64_s|_wctime64_s|_ctime64_s|_time64_s'
w2k='AddVectoredExceptionHandler|RemoveVectoredExceptionHandler|GetModuleHandleEx|getaddrinfo|freeaddrinfo|getnameinfo|GetNativeSystemInfo|IsWow64Process|AttachConsole|GetConsoleProcessList'
fail=0
for exe in "$@"; do
    names=$("$objdump" -p "$exe" | awk '/DLL Name:/ {dll=$3; next} /^[[:space:]]*$/ {dll=""} dll != "" && /^[[:space:]]+[0-9a-f]+[[:space:]]/ && $NF ~ /^[A-Za-z_][A-Za-z0-9_@]*$/ {print dll ":" $NF}' | sort -u)
    count=$(echo "$names" | grep -c : || true)
    if [ "$count" -lt 10 ]; then
        echo "FAIL $exe: the import table was not read ($count functions)"; "$objdump" -p "$exe" | grep -A3 "DLL Name" | head -8
        fail=1; continue
    fi
    echo "$exe: $count imports from $(echo "$names" | cut -d: -f1 | sort -u | tr '\n' ' ')"
    bad=$(echo "$names" | grep -E ":($vista)" || true)
    if [ -n "$bad" ]; then
        echo "FAIL $exe imports what Windows XP lacks:"; echo "$bad" | sed 's/^/  /'; fail=1
    fi
    old=$(echo "$names" | grep -E ":($w2k)" || true)
    if [ -n "$old" ]; then
        echo "note: $exe imports what Windows 2000 lacks:"; echo "$old" | sed 's/^/  /'
    fi
done
[ "$fail" = 0 ] && echo "PASS nothing from Vista or later is imported"
exit $fail
