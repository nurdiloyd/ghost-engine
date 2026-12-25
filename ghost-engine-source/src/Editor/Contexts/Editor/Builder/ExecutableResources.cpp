#include "Contexts/Editor/Builder/ExecutableResources.h"

#ifdef _WIN32

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace
{
    // An .ico file is a header, an entry for each picture and the pictures. In
    // an executable the header and the entries are one resource, the group,
    // and each picture is a resource of its own: an entry there ends in the
    // picture's number (2 bytes) where the file's ends in its offset (4).
    constexpr size_t kHeaderSize = 6;
    constexpr size_t kFileEntrySize = 16;
    constexpr size_t kGroupEntrySize = 14;
    constexpr size_t kSharedEntrySize = 12;
    constexpr size_t kLengthInEntry = 8;
    constexpr size_t kOffsetInEntry = 12;

    const wchar_t* const kGroupName = L"GLFW_ICON";

    // RT_ICON, RT_GROUP_ICON and RT_VERSION, which are narrow names in a build
    // without UNICODE.
    const LPCWSTR kPictureType = MAKEINTRESOURCEW(3);
    const LPCWSTR kGroupType = MAKEINTRESOURCEW(14);
    const LPCWSTR kVersionType = MAKEINTRESOURCEW(16);

    // The version block's one text table: US English in UTF-16, as the
    // player's own is. A reader takes a table whatever its own language.
    constexpr WORD kTextLanguage = 0x0409;
    constexpr WORD kTextCodePage = 1200;
    const wchar_t* const kTextTable = L"040904B0";

    // A program just written is often held for a moment by the system's virus
    // scanner, and the update refused.
    constexpr int kAttempts = 10;
    constexpr std::chrono::milliseconds kBetweenAttempts(200);

    struct Icon
    {
        std::vector<uint8_t> group;
        std::vector<std::vector<uint8_t>> pictures;
    };

    // A resource already in the executable: its type, its name (a number or a
    // string) and its language, which together are what takes it out.
    struct Resource
    {
        LPCWSTR type = nullptr;
        bool isNumbered = false;
        WORD number = 0;
        std::wstring name;
        WORD language = 0;

        LPCWSTR Name() const
        {
            return isNumbered ? MAKEINTRESOURCEW(number) : name.c_str();
        }
    };

    template <typename Value>
    Value ReadValue(const std::vector<uint8_t>& bytes, size_t offset)
    {
        Value value = 0;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }

    std::string LastErrorText(const std::string& what)
    {
        return what + " (Windows error " + std::to_string(GetLastError()) + ")";
    }

    bool ReadIcon(const std::filesystem::path& iconFile, Icon& icon, std::string& problem)
    {
        std::ifstream input(iconFile, std::ios::binary);
        if (!input.is_open())
        {
            problem = "the file is not there";
            return false;
        }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
        const bool isIcon = bytes.size() >= kHeaderSize && ReadValue<uint16_t>(bytes, 0) == 0 &&
                            ReadValue<uint16_t>(bytes, 2) == 1;
        const size_t count = isIcon ? ReadValue<uint16_t>(bytes, 4) : 0;
        if (count == 0 || bytes.size() < kHeaderSize + count * kFileEntrySize)
        {
            problem = "the file is not a Windows icon (.ico)";
            return false;
        }

        icon.group.assign(bytes.begin(), bytes.begin() + kHeaderSize);
        for (size_t index = 0; index < count; index++)
        {
            const size_t entry = kHeaderSize + index * kFileEntrySize;
            const size_t length = ReadValue<uint32_t>(bytes, entry + kLengthInEntry);
            const size_t offset = ReadValue<uint32_t>(bytes, entry + kOffsetInEntry);
            if (length == 0 || offset > bytes.size() || length > bytes.size() - offset)
            {
                problem = "the icon file is cut short";
                return false;
            }
            const uint16_t number = static_cast<uint16_t>(index + 1);
            icon.group.insert(icon.group.end(), bytes.begin() + entry, bytes.begin() + entry + kSharedEntrySize);
            icon.group.push_back(static_cast<uint8_t>(number & 0xFF));
            icon.group.push_back(static_cast<uint8_t>(number >> 8));
            icon.pictures.emplace_back(bytes.begin() + offset, bytes.begin() + offset + length);
        }
        static_assert(kGroupEntrySize == kSharedEntrySize + sizeof(uint16_t), "an entry is what it shares and a number");
        return true;
    }

    BOOL CALLBACK CollectLanguage(HMODULE, LPCWSTR type, LPCWSTR name, WORD language, LONG_PTR parameter)
    {
        Resource resource;
        resource.type = type;
        resource.isNumbered = IS_INTRESOURCE(name);
        if (resource.isNumbered)
        {
            resource.number = static_cast<WORD>(reinterpret_cast<ULONG_PTR>(name));
        }
        else
        {
            resource.name = name;
        }
        resource.language = language;
        reinterpret_cast<std::vector<Resource>*>(parameter)->push_back(resource);
        return TRUE;
    }

    BOOL CALLBACK CollectName(HMODULE module, LPCWSTR type, LPWSTR name, LONG_PTR parameter)
    {
        EnumResourceLanguagesW(module, type, name, CollectLanguage, parameter);
        return TRUE;
    }

    // What takes the place of the resources of its type.
    struct NewResource
    {
        LPCWSTR type = nullptr;
        LPCWSTR name = nullptr;
        std::vector<uint8_t> bytes;
    };

    bool Find(const std::filesystem::path& executable, const std::vector<LPCWSTR>& types, std::vector<Resource>& found,
              std::string& problem)
    {
        HMODULE module = LoadLibraryExW(executable.c_str(), nullptr,
                                        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (module == nullptr)
        {
            problem = LastErrorText("the executable could not be read");
            return false;
        }
        for (LPCWSTR type : types)
        {
            // Finding none is no failure: there is then nothing to take out.
            EnumResourceNamesW(module, type, CollectName, reinterpret_cast<LONG_PTR>(&found));
        }
        FreeLibrary(module);
        return true;
    }

    bool Write(const std::filesystem::path& executable, const std::vector<Resource>& old,
               const std::vector<NewResource>& resources, std::string& problem)
    {
        HANDLE update = BeginUpdateResourceW(executable.c_str(), FALSE);
        if (update == nullptr)
        {
            problem = LastErrorText("the executable could not be opened for writing");
            return false;
        }

        // In the language the engine's were in, so no reader finds two.
        const WORD language = old.empty() ? MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL) : old.front().language;
        bool isWritten = true;
        for (const Resource& resource : old)
        {
            isWritten = isWritten &&
                        UpdateResourceW(update, resource.type, resource.Name(), resource.language, nullptr, 0);
        }
        for (const NewResource& resource : resources)
        {
            isWritten = isWritten &&
                        UpdateResourceW(update, resource.type, resource.name, language,
                                        const_cast<uint8_t*>(resource.bytes.data()),
                                        static_cast<DWORD>(resource.bytes.size()));
        }
        if (!isWritten)
        {
            problem = LastErrorText("it could not be put in");
            EndUpdateResourceW(update, TRUE);
            return false;
        }
        if (!EndUpdateResourceW(update, FALSE))
        {
            problem = LastErrorText("the executable could not be written");
            return false;
        }
        return true;
    }

    // Every resource of `types` out and `resources` in, in one write.
    bool Replace(const std::filesystem::path& executable, const std::vector<LPCWSTR>& types,
                 const std::vector<NewResource>& resources, std::string& problem)
    {
        std::vector<Resource> old;
        if (!Find(executable, types, old, problem))
        {
            return false;
        }
        for (int attempt = 1; attempt <= kAttempts; attempt++)
        {
            if (Write(executable, old, resources, problem))
            {
                problem.clear();
                return true;
            }
            if (attempt < kAttempts)
            {
                std::this_thread::sleep_for(kBetweenAttempts);
            }
        }
        return false;
    }

    std::wstring Wide(const std::string& text)
    {
        const int length =
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
        return wide;
    }

    void AppendWord(std::vector<uint8_t>& bytes, size_t value)
    {
        bytes.push_back(static_cast<uint8_t>(value & 0xFF));
        bytes.push_back(static_cast<uint8_t>((value >> 8) & 0xFF));
    }

    void AppendText(std::vector<uint8_t>& bytes, const std::wstring& text)
    {
        for (wchar_t character : text)
        {
            AppendWord(bytes, character);
        }
        AppendWord(bytes, 0);
    }

    void PadToFour(std::vector<uint8_t>& bytes)
    {
        while (bytes.size() % 4 != 0)
        {
            bytes.push_back(0);
        }
    }

    // One node of a version block: its length, its value's length (counted in
    // characters when it is a text), whether it is a text, its key, its value
    // and its children, each beginning on a four-byte boundary.
    std::vector<uint8_t> VersionNode(const std::wstring& key, bool isText, const std::vector<uint8_t>& value,
                                     const std::vector<std::vector<uint8_t>>& children)
    {
        std::vector<uint8_t> node;
        AppendWord(node, 0);
        AppendWord(node, isText ? value.size() / sizeof(wchar_t) : value.size());
        AppendWord(node, isText ? 1 : 0);
        AppendText(node, key);
        PadToFour(node);
        node.insert(node.end(), value.begin(), value.end());
        for (const std::vector<uint8_t>& child : children)
        {
            PadToFour(node);
            node.insert(node.end(), child.begin(), child.end());
        }
        node[0] = static_cast<uint8_t>(node.size() & 0xFF);
        node[1] = static_cast<uint8_t>((node.size() >> 8) & 0xFF);
        return node;
    }

    std::vector<uint8_t> VersionText(const std::wstring& key, const std::wstring& text)
    {
        std::vector<uint8_t> value;
        AppendText(value, text);
        return VersionNode(key, true, value, {});
    }
}

bool ExecutableResources::SetIcon(const std::filesystem::path& executable, const std::filesystem::path& iconFile,
                                  std::string& problem)
{
    Icon icon;
    if (!ReadIcon(iconFile, icon, problem))
    {
        return false;
    }
    std::vector<NewResource> resources;
    for (size_t index = 0; index < icon.pictures.size(); index++)
    {
        resources.push_back({kPictureType, MAKEINTRESOURCEW(index + 1), icon.pictures[index]});
    }
    resources.push_back({kGroupType, kGroupName, icon.group});
    return Replace(executable, {kGroupType, kPictureType}, resources, problem);
}

bool ExecutableResources::SetDetails(const std::filesystem::path& executable, const Details& details,
                                     std::string& problem)
{
    const std::wstring title = Wide(details.title);
    // The version is written for a project without one too, as 0: .NET's
    // reader takes a table that has no FileVersion for an empty one.
    const std::wstring version = std::to_wstring(details.version);
    const std::vector<std::vector<uint8_t>> texts = {VersionText(L"FileDescription", title),
                                                     VersionText(L"FileVersion", version),
                                                     VersionText(L"InternalName", title),
                                                     VersionText(L"OriginalFilename", Wide(details.fileName)),
                                                     VersionText(L"ProductName", title),
                                                     VersionText(L"ProductVersion", version)};

    VS_FIXEDFILEINFO fixed = {};
    fixed.dwSignature = VS_FFI_SIGNATURE;
    fixed.dwStrucVersion = VS_FFI_STRUCVERSION;
    fixed.dwFileVersionMS = MAKELONG(0, details.version > 0xFFFF ? 0xFFFF : details.version);
    fixed.dwProductVersionMS = fixed.dwFileVersionMS;
    fixed.dwFileFlagsMask = VS_FFI_FILEFLAGSMASK;
    fixed.dwFileOS = VOS_NT_WINDOWS32;
    fixed.dwFileType = VFT_APP;
    std::vector<uint8_t> fixedBytes(sizeof(fixed));
    std::memcpy(fixedBytes.data(), &fixed, sizeof(fixed));

    std::vector<uint8_t> translation;
    AppendWord(translation, kTextLanguage);
    AppendWord(translation, kTextCodePage);
    const std::vector<uint8_t> block =
        VersionNode(L"VS_VERSION_INFO", false, fixedBytes,
                    {VersionNode(L"StringFileInfo", true, {}, {VersionNode(kTextTable, true, {}, texts)}),
                     VersionNode(L"VarFileInfo", true, {},
                                 {VersionNode(L"Translation", false, translation, {})})});
    if (block.size() > 0xFFFF)
    {
        problem = "its title is too long";
        return false;
    }
    return Replace(executable, {kVersionType}, {{kVersionType, MAKEINTRESOURCEW(VS_VERSION_INFO), block}}, problem);
}

#endif
