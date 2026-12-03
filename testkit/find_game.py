"""Prints the Steam HITMAN 3 folder (the one with Retail inside), or nothing.
Reads Steam's path from the registry and every library from libraryfolders.vdf."""
import os
import re
import sys


def steam_roots():
    roots = []
    try:
        import winreg
        for hive, key in ((winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam"),
                          (winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\WOW6432Node\Valve\Steam")):
            try:
                with winreg.OpenKey(hive, key) as k:
                    for name in ("SteamPath", "InstallPath"):
                        try:
                            roots.append(winreg.QueryValueEx(k, name)[0])
                        except OSError:
                            pass
            except OSError:
                pass
    except ImportError:
        pass
    roots.append(r"C:\Program Files (x86)\Steam")
    libs = []
    for root in roots:
        vdf = os.path.join(root, "steamapps", "libraryfolders.vdf")
        if os.path.isfile(vdf):
            libs += [p.replace("\\\\", "\\") for p in re.findall(r'"path"\s+"([^"]+)"', open(vdf, encoding="utf-8", errors="ignore").read())]
        libs.append(root)
    return libs


for lib in steam_roots():
    folder = os.path.join(lib, "steamapps", "common", "HITMAN 3")
    if os.path.isfile(os.path.join(folder, "Retail", "HITMAN3.exe")):
        print(os.path.normpath(folder))
        sys.exit(0)
sys.exit(1)
