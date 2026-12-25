#include "Contexts/Editor/Builder/ExecutableIcon.h"

#ifdef _WIN32

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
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

    // RT_ICON and RT_GROUP_ICON, which are narrow names in a build without
    // UNICODE.
    const LPCWSTR kPictureType = MAKEINTRESOURCEW(3);
    const LPCWSTR kGroupType = MAKEINTRESOURCEW(14);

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

    bool FindIcons(const std::filesystem::path& executable, std::vector<Resource>& found, std::string& problem)
    {
        HMODULE module = LoadLibraryExW(executable.c_str(), nullptr,
                                        LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if (module == nullptr)
        {
            problem = LastErrorText("the executable could not be read");
            return false;
        }
        // Finding none is no failure: there is then nothing to take out.
        EnumResourceNamesW(module, kGroupType, CollectName, reinterpret_cast<LONG_PTR>(&found));
        EnumResourceNamesW(module, kPictureType, CollectName, reinterpret_cast<LONG_PTR>(&found));
        FreeLibrary(module);
        return true;
    }

    bool Write(const std::filesystem::path& executable, const Icon& icon, const std::vector<Resource>& old,
               std::string& problem)
    {
        HANDLE update = BeginUpdateResourceW(executable.c_str(), FALSE);
        if (update == nullptr)
        {
            problem = LastErrorText("the executable could not be opened for writing");
            return false;
        }

        // In the language the engine's was in, so no reader finds two.
        WORD language = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
        bool isWritten = true;
        for (const Resource& resource : old)
        {
            if (resource.type == kGroupType)
            {
                language = resource.language;
            }
            isWritten = isWritten &&
                        UpdateResourceW(update, resource.type, resource.Name(), resource.language, nullptr, 0);
        }
        for (size_t index = 0; index < icon.pictures.size(); index++)
        {
            const std::vector<uint8_t>& picture = icon.pictures[index];
            isWritten = isWritten &&
                        UpdateResourceW(update, kPictureType, MAKEINTRESOURCEW(index + 1), language,
                                        const_cast<uint8_t*>(picture.data()), static_cast<DWORD>(picture.size()));
        }
        isWritten = isWritten &&
                    UpdateResourceW(update, kGroupType, kGroupName, language,
                                    const_cast<uint8_t*>(icon.group.data()), static_cast<DWORD>(icon.group.size()));
        if (!isWritten)
        {
            problem = LastErrorText("the icon could not be put in");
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
}

bool ExecutableIcon::Replace(const std::filesystem::path& executable, const std::filesystem::path& iconFile,
                             std::string& problem)
{
    Icon icon;
    std::vector<Resource> old;
    if (!ReadIcon(iconFile, icon, problem) || !FindIcons(executable, old, problem))
    {
        return false;
    }
    for (int attempt = 1; attempt <= kAttempts; attempt++)
    {
        if (Write(executable, icon, old, problem))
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

#endif
