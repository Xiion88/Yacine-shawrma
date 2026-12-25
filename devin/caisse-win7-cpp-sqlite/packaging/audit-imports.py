#!/usr/bin/env python3
"""Fail the build if the XP exe imports any Vista-or-newer function.

Usage: audit-imports.py <exe> [objdump]
Parses objdump -p import table, prints every imported function per DLL,
and exits 1 if a known post-XP (Vista+) function is imported.
Added after V2.3.1 failed on real XP: GetThreadId (Vista+) was imported
via libgcc gthr-win32.o although subsystem/DLL names looked XP-safe.
"""
import re, subprocess, sys

# Functions introduced in Windows Vista (6.0) or later, by DLL (lowercase).
VISTA_PLUS = {
    "kernel32.dll": {
        "getthreadid", "getprocessid", "initializeconditionvariable",
        "sleepconditionvariablecs", "sleepconditionvariablesrw",
        "wakeconditionvariable", "wakeallconditionvariable",
        "initializesrwlock", "acquiresrwlockexclusive",
        "acquiresrwlockshared", "releasesrwlockexclusive",
        "releasesrwlockshared", "tryacquiresrwlockexclusive",
        "tryacquiresrwlockshared", "initonceexecuteonce",
        "initoncebegininitialize", "initoncecomplete",
        "gettickcount64", "getfileinformationbyhandleex",
        "setfileinformationbyhandle", "getfinalpathnamebyhandlea",
        "getfinalpathnamebyhandlew", "createfiletransactedw",
        "getphysicallyinstalledsystemmemory", "queryfullprocessimagenamea",
        "queryfullprocessimagenamew", "getlogicalprocessorinformationex",
        "getnumaavailablenodememoryex", "createremotethreadex",
        "getthreadidofthread", "setthreadpoolthreadmaximum",
        "createwaitabletimerexw", "setwaitabletimerex",
        "cancelioex", "getqueuedcompletionstatusex",
        "setfileiooverlappedrange", "iswow64process2",
        "getsystemtimepreciseasfiletime", "setprocessmitigationpolicy",
        "getprocessmitigationpolicy", "virtualalloc2", "mapviewoffile3",
        "createfile2", "getfileinformationbyname",
        "getoverlappedresultex", "waitonaddress", "wakebyaddresssingle",
        "wakebyaddressall", "discardvirtualmemory",
        "getsystemcpusetinformation", "setthreaddescription",
        "getthreaddescription", "setprocessinformation",
        "getprocessinformation", "createprocessasuserw",  # exists XP; kept out below
    },
    "user32.dll": {
        "getdpiwindow", "getdpiforsystem", "setprocessdpiaware",
        "setprocessdpiawareness", "setprocessdpiawarenesscontext",
        "getwindowdisplayaffinity", "setwindowdisplayaffinity",
        "shutdownblockreasoncreate", "getgestureinfo", "gettouchinputinfo",
        "registertouchwindow", "changemessagefilterex",
        "getcurrentinputmessagesource", "getpointerinfo",
        "enablemouseinpointer", "getdpiforwindow",
    },
    "shell32.dll": {
        "shcreateitemfromparsingname", "shgetknownfolderpath",
        "shgetpropertykeyfromname", "shellnotifymessagew",
    },
    "advapi32.dll": {
        "reggetvaluea", "reggetvaluew", "regsetkeyvaluea",
        "regsetkeyvaluew", "eventregister", "eventwrite",
    },
    "gdi32.dll": {"getfontresourceinfo", "d3dkmtopenadapterfromhdc"},
}
VISTA_PLUS["kernel32.dll"].discard("createprocessasuserw")  # XP-safe

def main():
    exe = sys.argv[1]
    objdump = sys.argv[2] if len(sys.argv) > 2 else "objdump"
    out = subprocess.check_output([objdump, "-p", exe], text=True, errors="ignore")
    m = re.search(r"The Import Tables(.*?)(?:The Export Tables|\Z)", out, re.S)
    sec = m.group(1) if m else out
    cur, imps = None, {}
    for line in sec.splitlines():
        dm = re.search(r"DLL Name:\s*(\S+)", line)
        if dm:
            cur = dm.group(1); imps.setdefault(cur, [])
            continue
        fm = re.match(r"\s*[0-9a-f]+\s+\d+\s+(\S+)\s*$", line)
        if fm and cur:
            imps[cur].append(fm.group(1))
    bad = []
    total = 0
    for dll, funcs in sorted(imps.items()):
        total += len(funcs)
        print(f"{dll}: {len(funcs)} functions")
        print("  " + " ".join(sorted(funcs)))
        deny = VISTA_PLUS.get(dll.lower(), set())
        for f in funcs:
            if f.lower() in deny:
                bad.append(f"{dll}!{f}")
    print(f"TOTAL imported functions checked: {total}")
    if bad:
        print("FAIL: Vista+ imports found (not on Windows XP): " + ", ".join(bad))
        return 1
    print("OK: zero Vista+ imports; all imported functions are XP-available (denylist audit).")
    return 0

if __name__ == "__main__":
    sys.exit(main())
