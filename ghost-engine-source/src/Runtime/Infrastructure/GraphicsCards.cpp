#include "Infrastructure/GraphicsCards.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// Before the two headers after it, whose names it gives a value here.
#include <initguid.h>
#include <devguid.h>
#include <devpkey.h>
#include <setupapi.h>

#include <cstdio>
#endif

#ifdef _WIN32
namespace
{
    // A property's bytes, empty where the device has none of that name and type.
    std::vector<BYTE> PropertyBytes(HDEVINFO devices, SP_DEVINFO_DATA& device, const DEVPROPKEY& key, DEVPROPTYPE type)
    {
        DEVPROPTYPE foundType = 0;
        DWORD size = 0;
        SetupDiGetDevicePropertyW(devices, &device, &key, &foundType, nullptr, 0, &size, 0);
        if (size == 0 || foundType != type)
        {
            return {};
        }
        std::vector<BYTE> bytes(size);
        if (SetupDiGetDevicePropertyW(devices, &device, &key, &foundType, bytes.data(), size, nullptr, 0) == FALSE)
        {
            return {};
        }
        return bytes;
    }

    // A text property, the first text of a list of them.
    std::string PropertyText(HDEVINFO devices, SP_DEVINFO_DATA& device, const DEVPROPKEY& key,
                             DEVPROPTYPE type = DEVPROP_TYPE_STRING)
    {
        const std::vector<BYTE> bytes = PropertyBytes(devices, device, key, type);
        if (bytes.size() < sizeof(wchar_t))
        {
            return std::string();
        }
        // Ended by a zero, as every text of the system's here is.
        const wchar_t* wide = reinterpret_cast<const wchar_t*>(bytes.data());
        const int length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
        if (length <= 1)
        {
            return std::string();
        }
        std::string text(static_cast<size_t>(length), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), length, nullptr, nullptr);
        text.resize(static_cast<size_t>(length) - 1);
        return text;
    }

    std::string DriverDate(HDEVINFO devices, SP_DEVINFO_DATA& device)
    {
        const std::vector<BYTE> bytes =
            PropertyBytes(devices, device, DEVPKEY_Device_DriverDate, DEVPROP_TYPE_FILETIME);
        SYSTEMTIME date = {};
        if (bytes.size() != sizeof(FILETIME) ||
            FileTimeToSystemTime(reinterpret_cast<const FILETIME*>(bytes.data()), &date) == FALSE)
        {
            return std::string();
        }
        char text[32] = {};
        std::snprintf(text, sizeof(text), "%04d-%02d-%02d", date.wYear, date.wMonth, date.wDay);
        return text;
    }

    // Who made the card, by the number every PCI device carries; empty for
    // any other, a virtual machine's among them.
    std::string MakerOf(const std::string& hardwareId)
    {
        struct Maker
        {
            const char* identifier;
            const char* name;
        };
        const Maker makers[] = {{"VEN_10DE", "NVIDIA"}, {"VEN_1002", "AMD"}, {"VEN_8086", "Intel"}};
        for (const Maker& maker : makers)
        {
            if (hardwareId.find(maker.identifier) != std::string::npos)
            {
                return maker.name;
            }
        }
        return std::string();
    }

    GraphicsCards::Card Describe(HDEVINFO devices, SP_DEVINFO_DATA& device)
    {
        GraphicsCards::Card card;
        card.hardwareId =
            PropertyText(devices, device, DEVPKEY_Device_HardwareIds, DEVPROP_TYPE_STRING_LIST);
        card.description = PropertyText(devices, device, DEVPKEY_Device_FriendlyName);
        if (card.description.empty())
        {
            card.description = PropertyText(devices, device, DEVPKEY_Device_DeviceDesc);
        }

        const std::string version = PropertyText(devices, device, DEVPKEY_Device_DriverVersion);
        const std::string date = DriverDate(devices, device);
        card.description += version.empty() ? std::string(", no driver") : ", driver " + version;
        card.description += (version.empty() || date.empty()) ? std::string() : " of " + date;

        // The driver Windows gives a card that has none of its maker's draws
        // the desktop and has no OpenGL. By who wrote it, since its name is in
        // the system's language.
        const std::string maker = MakerOf(card.hardwareId);
        if (!maker.empty() && PropertyText(devices, device, DEVPKEY_Device_DriverProvider) == "Microsoft")
        {
            card.description += ", which is Windows' own: " + maker + "'s is not installed";
        }

        const std::vector<BYTE> problem =
            PropertyBytes(devices, device, DEVPKEY_Device_ProblemCode, DEVPROP_TYPE_UINT32);
        if (problem.size() == sizeof(UINT32))
        {
            const UINT32 code = *reinterpret_cast<const UINT32*>(problem.data());
            if (code != 0)
            {
                card.description += ", not working (code " + std::to_string(code) + " in the Device Manager)";
            }
        }
        return card;
    }
}
#endif

std::vector<GraphicsCards::Card> GraphicsCards::Read()
{
    std::vector<Card> cards;
#ifdef _WIN32
    HDEVINFO devices = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY, nullptr, nullptr, DIGCF_PRESENT);
    if (devices == INVALID_HANDLE_VALUE)
    {
        return cards;
    }
    SP_DEVINFO_DATA device = {};
    device.cbSize = sizeof(device);
    for (DWORD index = 0; SetupDiEnumDeviceInfo(devices, index, &device) != FALSE; index++)
    {
        cards.push_back(Describe(devices, device));
    }
    SetupDiDestroyDeviceInfoList(devices);
#endif
    return cards;
}

std::string GraphicsCards::InWords(const std::vector<Card>& cards)
{
    std::string words;
    for (const Card& card : cards)
    {
        words += (words.empty() ? "" : "; ") + card.description;
    }
    return words;
}
