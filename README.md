# Caisse Shawarma +213 — Windows 7 SP1 32-bit
Native C++ Win32 (i686, static, no Rust, no Python) + SQLite 3.50.4 amalgamation embedded statically (src/sqlite/, public domain, no DLL). Primary store caisse-win7.db (WAL, synchronous=FULL, integrity_check); legacy caisse-win7.dat auto-migrates and stays as export. Build: ./build.sh
Installer: packaging/installer-win7.nsi (NSIS). Selftest: exe --selftest <dir>
Specs: see GUIDE-DARIJA.txt. Data: ProgramData\Shawarma213\CaisseWin7

GitHub note: src/sqlite/sqlite3.c is stored split under src/sqlite/parts/ (upload size limit); build.sh reassembles it automatically. Binary assets (images/icons/fonts/.ico) and the Setup.exe are not in this Git snapshot; they are in the local release ZIP.
