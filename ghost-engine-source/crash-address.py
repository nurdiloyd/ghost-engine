"""Turns a crash report's "module + offset" into a function's name with
Windows' own DbgHelp and the debug information an export kept beside it:

    python ghost-engine-source/crash-address.py <image .dll or .exe> <folder of .pdb files> <offset in hex>

The image is the export's own (ghost-engine-runtime.dll, PlugIns/<module>.dll or
the .exe), the folder the "<export>-symbols" an export lays beside itself, and the
offset what the report's .txt says after the module's name (sands-engine.md E11).
Windows only.
"""
import ctypes
import ctypes.wintypes as wintypes
import sys

image, symbols, offset = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)

dbghelp = ctypes.WinDLL("dbghelp.dll")
kernel32 = ctypes.WinDLL("kernel32.dll")


class SYMBOL_INFO(ctypes.Structure):
    _fields_ = [("SizeOfStruct", wintypes.ULONG), ("TypeIndex", wintypes.ULONG), ("Reserved", ctypes.c_ulonglong * 2),
                ("Index", wintypes.ULONG), ("Size", wintypes.ULONG), ("ModBase", ctypes.c_ulonglong),
                ("Flags", wintypes.ULONG), ("Value", ctypes.c_ulonglong), ("Address", ctypes.c_ulonglong),
                ("Register", wintypes.ULONG), ("Scope", wintypes.ULONG), ("Tag", wintypes.ULONG),
                ("NameLen", wintypes.ULONG), ("MaxNameLen", wintypes.ULONG), ("Name", ctypes.c_char * 1024)]


class IMAGEHLP_LINE64(ctypes.Structure):
    _fields_ = [("SizeOfStruct", wintypes.DWORD), ("Key", ctypes.c_void_p), ("LineNumber", wintypes.DWORD),
                ("FileName", ctypes.c_char_p), ("Address", ctypes.c_ulonglong)]


dbghelp.SymSetOptions.argtypes = [wintypes.DWORD]
dbghelp.SymInitialize.argtypes = [wintypes.HANDLE, ctypes.c_char_p, wintypes.BOOL]
dbghelp.SymLoadModuleEx.argtypes = [wintypes.HANDLE, wintypes.HANDLE, ctypes.c_char_p, ctypes.c_char_p,
                                    ctypes.c_ulonglong, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD]
dbghelp.SymLoadModuleEx.restype = ctypes.c_ulonglong
dbghelp.SymFromAddr.argtypes = [wintypes.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(ctypes.c_ulonglong),
                                ctypes.POINTER(SYMBOL_INFO)]
dbghelp.SymGetLineFromAddr64.argtypes = [wintypes.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(wintypes.DWORD),
                                         ctypes.POINTER(IMAGEHLP_LINE64)]

SYMOPT_UNDNAME, SYMOPT_LOAD_LINES, SYMOPT_EXACT_SYMBOLS = 0x2, 0x10, 0x400
process = wintypes.HANDLE(0x5A17)
dbghelp.SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES | SYMOPT_EXACT_SYMBOLS)
if not dbghelp.SymInitialize(process, symbols.encode("mbcs"), False):
    sys.exit("SymInitialize failed")
base = 0x10000000
loaded = dbghelp.SymLoadModuleEx(process, None, image.encode("mbcs"), None, base, 0, None, 0)
if not loaded:
    sys.exit("SymLoadModuleEx failed: %d" % kernel32.GetLastError())
symbol = SYMBOL_INFO()
symbol.SizeOfStruct = ctypes.sizeof(SYMBOL_INFO) - 1024
symbol.MaxNameLen = 1023
displacement = ctypes.c_ulonglong(0)
if not dbghelp.SymFromAddr(process, base + offset, ctypes.byref(displacement), ctypes.byref(symbol)):
    sys.exit("no symbol at +0x%X (error %d): the .pdb is missing or is not this image's" % (offset, kernel32.GetLastError()))
line = IMAGEHLP_LINE64()
line.SizeOfStruct = ctypes.sizeof(IMAGEHLP_LINE64)
lineDisplacement = wintypes.DWORD(0)
where = ""
if dbghelp.SymGetLineFromAddr64(process, base + offset, ctypes.byref(lineDisplacement), ctypes.byref(line)):
    where = " (%s:%d)" % (line.FileName.decode("mbcs", "replace"), line.LineNumber)
print("+0x%X is %s + 0x%X%s" % (offset, symbol.Name.decode("mbcs", "replace"), displacement.value, where))
