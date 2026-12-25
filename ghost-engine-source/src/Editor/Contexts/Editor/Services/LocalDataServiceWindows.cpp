// LocalDataService::MoveProjectToTrash on Windows: the Recycle Bin, beside
// LocalDataServiceMacOS.mm's Trash, OpenWithSystem and the folder picker
// Home's Open Project shows. Compiled on Windows only (windows-port.md D8 and
// D11).
//
// SHFileOperationW and not IFileOperation: the latter needs a single-threaded
// COM apartment, and miniaudio has already made the main thread a
// multi-threaded one by the time Home's delete runs (MiniaudioConfig.h). The
// shell function needs no COM at all.

#include "Contexts/Editor/Services/LocalDataService.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

// BendGUI's stb_image, whose code its BendGUI.cpp holds: the editor links it.
#include <stb/stb_image.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

namespace
{
    std::wstring WideFromUtf8(const std::string& text)
    {
        if (text.empty())
        {
            return std::wstring();
        }
        int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
        return wide;
    }
}

// The Recycle Bin rather than a delete: a project can be a source tree someone
// keeps in git, and Home's delete is one click on a row (one-project-shape.md D2a).
bool LocalDataService::MoveProjectToTrash(const std::string& projectDirectory, std::string& outReason)
{
    std::error_code error;
    std::filesystem::path directory = std::filesystem::absolute(std::filesystem::path(WideFromUtf8(projectDirectory)),
                                                                error)
                                          .lexically_normal();
    if (error || !std::filesystem::is_directory(directory, error))
    {
        outReason = "the directory is not there";
        return false;
    }

    // A network share has no Recycle Bin: the shell would delete it for good
    // and say nothing, so it is refused rather than lost.
    std::wstring root = directory.root_path().wstring();
    if (GetDriveTypeW(root.c_str()) == DRIVE_REMOTE)
    {
        outReason = "it is on a network drive, which has no Recycle Bin; delete it there yourself";
        return false;
    }

    // The shell takes a list of paths, each ended by a NUL and the list by a
    // second one.
    std::wstring paths = directory.wstring();
    while (!paths.empty() && (paths.back() == L'\\' || paths.back() == L'/'))
    {
        paths.pop_back();
    }
    paths.push_back(L'\0');
    paths.push_back(L'\0');

    SHFILEOPSTRUCTW operation = {};
    operation.wFunc = FO_DELETE;
    operation.pFrom = paths.c_str();
    operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    int result = SHFileOperationW(&operation);
    if (result != 0)
    {
        outReason = "the shell refused (code " + std::to_string(result) + "); is a file in it open?";
        return false;
    }
    if (operation.fAnyOperationsAborted)
    {
        outReason = "the move was cancelled";
        return false;
    }
    return true;
}

// ShellExecuteW, from the same shell library as the Recycle Bin above. It
// answers a number above 32 when it handed the target on.
bool LocalDataService::OpenWithSystem(const std::string& target, std::string& outReason)
{
    std::wstring wideTarget = WideFromUtf8(target);
    HINSTANCE result = ShellExecuteW(nullptr, L"open", wideTarget.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    INT_PTR code = reinterpret_cast<INT_PTR>(result);
    if (code <= 32)
    {
        outReason = "the shell had nothing to open it with (code " + std::to_string(code) + ")";
        return false;
    }
    return true;
}

// The folder picker: IFileOpenDialog, which needs a single-threaded COM
// apartment that the main thread is not (miniaudio made it a multi-threaded
// one, above) and whose Show does not return until it is answered. So it runs
// on a joinable thread of its own, in an apartment of that thread's, owned by
// the editor's window, which it disables while it is up as a modal dialog
// would; the main thread goes on drawing and answering the agent server.
namespace
{
    std::thread g_folderThread;
    std::atomic<bool> g_isChoosingFolder{false};
    std::atomic<DWORD> g_folderThreadId{0};
    // Written by the picker's thread as it ends, taken by the main thread.
    std::mutex g_folderMutex;
    LocalDataService::FolderChoice g_folderChoice = LocalDataService::FolderChoice::None;
    std::string g_chosenFolder;

    std::string Utf8FromWide(const wchar_t* text)
    {
        if (text == nullptr || text[0] == L'\0')
        {
            return std::string();
        }
        int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
        if (length <= 1)
        {
            return std::string();
        }
        std::string narrow(static_cast<size_t>(length - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text, -1, narrow.data(), length, nullptr, nullptr);
        return narrow;
    }

    void ChooseFolderOnItsThread(HWND owner, std::wstring prompt, LocalDataService::Choosing choosing)
    {
        g_folderThreadId = GetCurrentThreadId();
        std::string folder;

        HRESULT apartment = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(apartment))
        {
            IFileOpenDialog* dialog = nullptr;
            if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))))
            {
                DWORD options = 0;
                dialog->GetOptions(&options);
                options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
                if (choosing == LocalDataService::Choosing::Folder)
                {
                    options |= FOS_PICKFOLDERS;
                }
                else
                {
                    const COMDLG_FILTERSPEC iconFiles[] = {{L"Icons and pictures", L"*.ico;*.png;*.jpg;*.jpeg"}};
                    dialog->SetFileTypes(1, iconFiles);
                    options |= FOS_FILEMUSTEXIST;
                }
                dialog->SetOptions(options);
                dialog->SetTitle(prompt.c_str());
                dialog->SetOkButtonLabel(L"Open");
                if (SUCCEEDED(dialog->Show(owner)))
                {
                    IShellItem* item = nullptr;
                    if (SUCCEEDED(dialog->GetResult(&item)))
                    {
                        PWSTR path = nullptr;
                        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                        {
                            folder = Utf8FromWide(path);
                            CoTaskMemFree(path);
                        }
                        item->Release();
                    }
                }
                dialog->Release();
            }
            CoUninitialize();
        }

        {
            std::lock_guard<std::mutex> lock(g_folderMutex);
            g_chosenFolder = folder;
            g_folderChoice = folder.empty() ? LocalDataService::FolderChoice::Cancelled
                                            : LocalDataService::FolderChoice::Chosen;
        }
        g_isChoosingFolder = false;
    }

    BOOL CALLBACK CloseThreadWindow(HWND window, LPARAM)
    {
        PostMessageW(window, WM_CLOSE, 0, 0);
        return TRUE;
    }

    // The thread once it has answered, so a new one can start.
    void JoinFinishedFolderThread()
    {
        if (g_folderThread.joinable() && !g_isChoosingFolder)
        {
            g_folderThread.join();
        }
    }
}

bool LocalDataService::BeginChoosingFolder(const std::string& prompt, std::string& outReason, Choosing choosing)
{
    JoinFinishedFolderThread();
    if (g_folderThread.joinable())
    {
        outReason = "the folder picker is already open";
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(g_folderMutex);
        g_folderChoice = FolderChoice::None;
        g_chosenFolder.clear();
    }
    g_folderThreadId = 0;
    g_isChoosingFolder = true;
    // The editor's window, while it is the active one: the dialog's owner.
    HWND owner = GetActiveWindow();
    g_folderThread = std::thread(ChooseFolderOnItsThread, owner, WideFromUtf8(prompt), choosing);
    return true;
}

bool LocalDataService::IsChoosingFolder()
{
    return g_isChoosingFolder;
}

LocalDataService::FolderChoice LocalDataService::TakeFolderChoice(std::string& outFolder)
{
    if (g_isChoosingFolder)
    {
        return FolderChoice::None;
    }
    JoinFinishedFolderThread();

    std::lock_guard<std::mutex> lock(g_folderMutex);
    FolderChoice choice = g_folderChoice;
    if (choice == FolderChoice::Chosen)
    {
        outFolder = g_chosenFolder;
    }
    g_folderChoice = FolderChoice::None;
    g_chosenFolder.clear();
    return choice;
}

void LocalDataService::StopChoosingFolder()
{
    // Closed as its Cancel would close it. The main thread keeps pumping its
    // messages while it waits: closing the dialog enables its owner, the
    // editor's window, by a message sent to this thread.
    while (g_isChoosingFolder)
    {
        DWORD threadId = g_folderThreadId;
        if (threadId != 0)
        {
            EnumThreadWindows(threadId, CloseThreadWindow, 0);
        }
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        Sleep(10);
    }
    JoinFinishedFolderThread();

    std::lock_guard<std::mutex> lock(g_folderMutex);
    g_folderChoice = FolderChoice::None;
    g_chosenFolder.clear();
}

std::string LocalDataService::DesktopDirectory()
{
    PWSTR widePath = nullptr;
    std::string desktop;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &widePath)) && widePath != nullptr)
    {
        desktop = std::filesystem::path(widePath).u8string();
    }
    CoTaskMemFree(widePath);
    return desktop;
}

bool LocalDataService::CopyPngToClipboard(const std::vector<unsigned char>& png, std::string& outReason)
{
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels, 4);
    if (pixels == nullptr)
    {
        outReason = "the picture could not be read back";
        return false;
    }

    // CF_DIB: a header and the rows bottom-up, blue, green, red and a byte
    // nobody reads, as a 32-bit BI_RGB bitmap has them.
    size_t rowBytes = static_cast<size_t>(width) * 4;
    size_t pixelBytes = rowBytes * static_cast<size_t>(height);
    HGLOBAL bitmapMemory = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + pixelBytes);
    HGLOBAL pngMemory = GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (bitmapMemory == nullptr || pngMemory == nullptr)
    {
        stbi_image_free(pixels);
        if (bitmapMemory != nullptr)
        {
            GlobalFree(bitmapMemory);
        }
        if (pngMemory != nullptr)
        {
            GlobalFree(pngMemory);
        }
        outReason = "there was no memory for the picture";
        return false;
    }

    unsigned char* bitmap = static_cast<unsigned char*>(GlobalLock(bitmapMemory));
    BITMAPINFOHEADER header = {};
    header.biSize = sizeof(BITMAPINFOHEADER);
    header.biWidth = width;
    header.biHeight = height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    header.biSizeImage = static_cast<DWORD>(pixelBytes);
    std::memcpy(bitmap, &header, sizeof(header));
    unsigned char* bitmapPixels = bitmap + sizeof(header);
    for (int row = 0; row < height; ++row)
    {
        const unsigned char* source = pixels + static_cast<size_t>(row) * rowBytes;
        unsigned char* destination = bitmapPixels + static_cast<size_t>(height - 1 - row) * rowBytes;
        for (int column = 0; column < width; ++column)
        {
            destination[column * 4 + 0] = source[column * 4 + 2];
            destination[column * 4 + 1] = source[column * 4 + 1];
            destination[column * 4 + 2] = source[column * 4 + 0];
            destination[column * 4 + 3] = 255;
        }
    }
    GlobalUnlock(bitmapMemory);
    stbi_image_free(pixels);

    std::memcpy(GlobalLock(pngMemory), png.data(), png.size());
    GlobalUnlock(pngMemory);

    // Another application may hold the clipboard for a moment: a few tries.
    bool isOpen = false;
    for (int attempt = 0; attempt < 5 && !isOpen; ++attempt)
    {
        isOpen = OpenClipboard(nullptr) != FALSE;
        if (!isOpen)
        {
            Sleep(10);
        }
    }
    if (!isOpen)
    {
        GlobalFree(bitmapMemory);
        GlobalFree(pngMemory);
        outReason = "another application holds the clipboard";
        return false;
    }

    EmptyClipboard();
    // Once placed, the clipboard owns the memory; what it refused is freed.
    bool isPlaced = SetClipboardData(CF_DIB, bitmapMemory) != nullptr;
    if (!isPlaced)
    {
        GlobalFree(bitmapMemory);
    }
    UINT pngFormat = RegisterClipboardFormatW(L"PNG");
    if (pngFormat == 0 || SetClipboardData(pngFormat, pngMemory) == nullptr)
    {
        GlobalFree(pngMemory);
    }
    CloseClipboard();

    if (!isPlaced)
    {
        outReason = "the clipboard refused the picture";
        return false;
    }
    return true;
}
