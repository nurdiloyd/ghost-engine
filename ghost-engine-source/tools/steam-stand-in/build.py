"""Build the stand-in for Steam's library, and check the player's shapes of it.

    python ghost-engine-source/tools/steam-stand-in/build.py [--check-only]

steam_stand_in.cpp becomes cache/steam-stand-in/steam_api64.dll: put in the
place of Steam's own beside an exported player, it lets two players on one
machine meet in a friends' room with no Steam running (the file says how).
check-shapes.cpp is compiled against the Steamworks SDK's headers when they are
there (STEAMWORKS_SDK, or the newest C:/tools/steamworks_sdk_*/sdk): it compiles
when src/Player/SteamShapes.h says what they say.
"""
import glob, os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(SOURCE, "cache", "steam-stand-in")


def compiler_environment():
    vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                           "Microsoft Visual Studio", "Installer", "vswhere.exe")
    found = subprocess.run([vswhere, "-latest", "-products", "*", "-requires",
                            "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                           capture_output=True, text=True).stdout.strip()
    if not found:
        sys.exit("No Visual Studio with the C++ compiler is found.")
    return os.path.join(found, "VC", "Auxiliary", "Build", "vcvars64.bat")


def run(line):
    answer = subprocess.run(line, shell=True, cwd=OUT, capture_output=True, text=True, errors="replace")
    if answer.returncode != 0:
        print(answer.stdout[-6000:] + answer.stderr[-2000:])
    return answer.returncode == 0


def main():
    os.makedirs(OUT, exist_ok=True)
    vcvars = compiler_environment()
    player = os.path.join(SOURCE, "src", "Player")
    sdk = os.environ.get("STEAMWORKS_SDK") or next(iter(sorted(glob.glob("C:/tools/steamworks_sdk_*/sdk"), reverse=True)), "")
    isGood = True
    if sdk and os.path.isdir(os.path.join(sdk, "public")):
        isGood = run('call "%s" >nul && cl /nologo /std:c++20 /EHsc /c /W3 /wd4996 /I"%s" /I"%s" "%s" /Fo:check-shapes.obj'
                     % (vcvars, player, os.path.join(sdk, "public"), os.path.join(HERE, "check-shapes.cpp")))
        print("The shapes are the SDK's." if isGood else "SteamShapes.h does not say what the SDK does.")
    else:
        print("No Steamworks SDK: the shapes are not checked.")
    if "--check-only" not in sys.argv:
        isBuilt = run('call "%s" >nul && cl /nologo /std:c++20 /EHsc /O2 /LD /I"%s" "%s" /Fo:steam_stand_in.obj '
                      '/Fe:steam_api64.dll ws2_32.lib' % (vcvars, player, os.path.join(HERE, "steam_stand_in.cpp")))
        print(os.path.join(OUT, "steam_api64.dll") if isBuilt else "The stand-in was not built.")
        isGood = isGood and isBuilt
    sys.exit(0 if isGood else 1)


if __name__ == "__main__":
    main()
