#include "Infrastructure/ReportSender.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/CrashReports.h"
#include "Infrastructure/SaveFiles.h"
#include "Infrastructure/SystemDialog.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <mutex>
#include <random>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace
{
    using Tags = std::vector<std::pair<std::string, std::string>>;

    // The end of a log is what matters: this much of it.
    constexpr size_t kMostLogBytes = 1024 * 1024;
    // Sentry lets no tag's value be longer.
    constexpr size_t kMostTagLetters = 200;
    constexpr int kRefusalWaitMilliseconds = 30000;

    // Sentry's address, taken apart.
    struct Address
    {
        std::string key;
        std::string host;
        std::string project;
        int port = 443;
        bool isSecure = true;
    };

    // What the thread is handed: a report's path, or a refusal's words.
    struct Job
    {
        std::string reportPath;
        std::string kind;
        std::string text;
        std::string logPath;
        std::vector<std::string> facts;
    };

    struct Sender
    {
        ReportSender::Destination destination;
        Address address;
        bool isThere = false;

        std::thread thread;
        std::mutex mutex;
        std::condition_variable changed;
        // Under the mutex, every one below.
        std::deque<Job> jobs;
        std::vector<std::string> lines;
        ReportSender::Progress progress = ReportSender::Progress::Nothing;
        bool isBusy = false;
        bool isStopping = false;
#ifdef _WIN32
        // The request under way, closed from the main thread to end it.
        HINTERNET request = nullptr;
#endif
    };

    // Never destroyed: a process that ends by exit() while something is being
    // sent must not end in the destructor of a thread still running.
    Sender& TheSender()
    {
        static Sender* sender = new Sender();
        return *sender;
    }

    bool ReadAddress(const std::string& text, Address& outAddress)
    {
        const size_t scheme = text.find("://");
        const size_t at = text.find('@');
        const size_t slash = text.rfind('/');
        if (scheme == std::string::npos || at == std::string::npos || slash == std::string::npos || at < scheme + 3 ||
            slash < at)
        {
            return false;
        }
        const std::string schemeName = text.substr(0, scheme);
        if (schemeName != "https" && schemeName != "http")
        {
            return false;
        }
        Address address;
        address.isSecure = schemeName == "https";
        address.port = address.isSecure ? 443 : 80;
        // An old address has a secret after the key, which is not asked for.
        address.key = text.substr(scheme + 3, at - scheme - 3);
        address.key = address.key.substr(0, address.key.find(':'));
        address.host = text.substr(at + 1, slash - at - 1);
        const size_t colon = address.host.find(':');
        if (colon != std::string::npos)
        {
            address.port = std::atoi(address.host.c_str() + colon + 1);
            address.host.resize(colon);
        }
        address.project = text.substr(slash + 1);
        const bool isWhole = !address.key.empty() && !address.host.empty() && !address.project.empty() &&
                             address.project.find_first_not_of("0123456789") == std::string::npos &&
                             address.port > 0 && address.port < 65536;
        if (isWhole)
        {
            outAddress = address;
        }
        return isWhole;
    }

    char AsFolded(char character)
    {
        if (character == '/')
        {
            return '\\';
        }
        return (character >= 'A' && character <= 'Z') ? static_cast<char>(character - 'A' + 'a') : character;
    }

    bool IsSameFolded(char first, char second)
    {
        return AsFolded(first) == AsFolded(second);
    }

    // The home folder's path, whose last word is the user's name; empty where
    // there is none worth looking for.
    std::string HomeFolder()
    {
        const char* home = std::getenv("USERPROFILE");
        const std::string folder = home != nullptr ? home : "";
        return folder.size() < 4 ? std::string() : folder;
    }

    // The home folder's path taken out of words, however its slashes and its
    // letters are written.
    std::string WithoutTheUser(const std::string& text)
    {
        const std::string wanted = HomeFolder();
        if (wanted.empty())
        {
            return text;
        }
        std::string kept;
        kept.reserve(text.size());
        auto from = text.begin();
        while (from != text.end())
        {
            const auto found = std::search(from, text.end(), wanted.begin(), wanted.end(), IsSameFolded);
            kept.append(from, found);
            if (found == text.end())
            {
                break;
            }
            kept += "%USERPROFILE%";
            from = found + static_cast<std::ptrdiff_t>(wanted.size());
        }
        return kept;
    }

    void StarOver(std::string& bytes, const std::string& wanted, size_t nameFrom, size_t letterSize)
    {
        auto from = bytes.begin();
        while (true)
        {
            const auto found = std::search(from, bytes.end(), wanted.begin(), wanted.end(), IsSameFolded);
            if (found == bytes.end())
            {
                return;
            }
            for (size_t index = nameFrom; index < wanted.size(); index++)
            {
                found[static_cast<std::ptrdiff_t>(index)] = (index - nameFrom) % letterSize == 0 ? '*' : '\0';
            }
            from = found + static_cast<std::ptrdiff_t>(wanted.size());
        }
    }

    // The user's name in the paths a dump holds, in either of Windows' letters,
    // written over with stars: every byte stays where it was.
    void HideTheUser(std::string& dump)
    {
        const std::string home = HomeFolder();
        const size_t slash = home.find_last_of("\\/");
        if (slash == std::string::npos || slash + 1 >= home.size())
        {
            return;
        }
        StarOver(dump, home, slash + 1, 1);
#ifdef _WIN32
        const std::wstring wideHome = std::filesystem::u8path(home).wstring();
        const std::string wideBytes(reinterpret_cast<const char*>(wideHome.data()), wideHome.size() * sizeof(wchar_t));
        StarOver(dump, wideBytes, (wideHome.find_last_of(L"\\/") + 1) * sizeof(wchar_t), sizeof(wchar_t));
#endif
    }

    std::string EndOf(const std::string& path)
    {
        std::string bytes;
        if (path.empty() || !SaveFiles::Read(path, bytes))
        {
            return std::string();
        }
        if (bytes.size() > kMostLogBytes)
        {
            bytes.erase(0, bytes.size() - kMostLogBytes);
        }
        return WithoutTheUser(bytes);
    }

    std::string RandomIdentifier()
    {
        std::random_device device;
        std::string identifier;
        for (int digit = 0; digit < 32; digit++)
        {
            identifier += "0123456789abcdef"[device() % 16];
        }
        return identifier;
    }

    std::string NowInWords()
    {
        const std::time_t now = std::time(nullptr);
        std::tm parts = {};
#ifdef _WIN32
        gmtime_s(&parts, &now);
#else
        gmtime_r(&now, &parts);
#endif
        char text[32] = {};
        std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &parts);
        return text;
    }

    std::vector<std::string> LinesOf(const std::string& text)
    {
        std::vector<std::string> lines;
        size_t from = 0;
        while (from < text.size())
        {
            size_t end = text.find('\n', from);
            end = end == std::string::npos ? text.size() : end;
            std::string line = text.substr(from, end - from);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            lines.push_back(line);
            from = end + 1;
        }
        return lines;
    }

    // The facts reports are looked through by, of CrashReports' "name: value"
    // lines. The others, whose values are nobody else's, stay in the words.
    Tags TagsOf(const std::vector<std::string>& lines)
    {
        Tags tags;
        const std::pair<const char*, const char*> wanted[] = {
            {"Graphics: ", "graphics"}, {"System: ", "system"}, {"Stage: ", "stage"}};
        for (const std::string& line : lines)
        {
            for (const std::pair<const char*, const char*>& fact : wanted)
            {
                const std::string beginning = fact.first;
                if (line.compare(0, beginning.size(), beginning) == 0 && line.size() > beginning.size())
                {
                    tags.push_back({fact.second, line.substr(beginning.size(), kMostTagLetters)});
                }
            }
        }
        return tags;
    }

    // The version of the run that left the report, which an update since may
    // have changed: the word before "(Ghost Engine 1377, shipping)" in its
    // first line, "Desert Sweepers 74 (Ghost Engine 1377, shipping)".
    std::string VersionOf(const std::string& heading)
    {
        const std::string before = heading.substr(0, heading.find(" ("));
        const size_t space = before.rfind(' ');
        const std::string version = space == std::string::npos ? std::string() : before.substr(space + 1);
        return (version.empty() || version[0] < '0' || version[0] > '9') ? std::string("unknown") : version;
    }

    struct Package
    {
        std::string path;
        std::string contentType;
        std::string body;
    };

    std::string Query(const Address& address)
    {
        return "?sentry_version=7&sentry_client=ghost-engine%2F1&sentry_key=" + address.key;
    }

    void AddField(std::string& body, const std::string& boundary, const std::string& name, const std::string& value)
    {
        body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value + "\r\n";
    }

    void AddFile(std::string& body, const std::string& boundary, const std::string& name, const std::string& fileName,
                 const std::string& contentType, const std::string& bytes)
    {
        body += "--" + boundary + "\r\nContent-Disposition: form-data; name=\"" + name + "\"; filename=\"" + fileName +
                "\"\r\nContent-Type: " + contentType + "\r\n\r\n";
        body += bytes;
        body += "\r\n";
    }

    Package MinidumpPackage(const Address& address, const std::string& release, const std::string& environment,
                            const Tags& tags, const std::string& dump, const std::string& words, const std::string& log)
    {
        const std::string boundary = "ghost-" + RandomIdentifier();
        Package package;
        package.path = "/api/" + address.project + "/minidump/" + Query(address);
        package.contentType = "multipart/form-data; boundary=" + boundary;
        AddField(package.body, boundary, "sentry[release]", release);
        AddField(package.body, boundary, "sentry[environment]", environment);
        for (const std::pair<std::string, std::string>& tag : tags)
        {
            AddField(package.body, boundary, "sentry[tags][" + tag.first + "]", tag.second);
        }
        AddFile(package.body, boundary, "upload_file_minidump", "crash.dmp", "application/octet-stream", dump);
        AddFile(package.body, boundary, "report", "report.txt", "text/plain", words);
        if (!log.empty())
        {
            AddFile(package.body, boundary, "log", "log.txt", "text/plain", log);
        }
        package.body += "--" + boundary + "--\r\n";
        return package;
    }

    void AddAttachment(std::string& body, const std::string& fileName, const std::string& bytes)
    {
        body += nlohmann::json({{"type", "attachment"},
                                {"length", bytes.size()},
                                {"filename", fileName},
                                {"content_type", "text/plain"}})
                    .dump() +
                "\n" + bytes + "\n";
    }

    // An event with no dump: what is said, and what it is gathered by.
    Package EventPackage(const Address& address, const std::string& release, const std::string& environment,
                         const Tags& tags, const std::string& kind, const std::string& words, const std::string& log)
    {
        const std::string identifier = RandomIdentifier();
        nlohmann::json event = {{"event_id", identifier},
                                {"timestamp", NowInWords()},
                                {"platform", "native"},
                                {"level", "fatal"},
                                {"release", release},
                                {"environment", environment},
                                {"logentry", {{"formatted", words}}},
                                {"fingerprint", {kind}},
                                {"tags", {{"kind", kind}}}};
        for (const std::pair<std::string, std::string>& tag : tags)
        {
            event["tags"][tag.first] = tag.second;
        }
        const std::string eventText = event.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);

        Package package;
        package.path = "/api/" + address.project + "/envelope/" + Query(address);
        package.contentType = "application/x-sentry-envelope";
        package.body = nlohmann::json({{"event_id", identifier}, {"sent_at", NowInWords()}}).dump() + "\n";
        package.body +=
            nlohmann::json({{"type", "event"}, {"length", eventText.size()}}).dump() + "\n" + eventText + "\n";
        if (!log.empty())
        {
            AddAttachment(package.body, "log.txt", log);
        }
        return package;
    }

    std::filesystem::path BesideReport(const std::string& reportPath, const char* ending)
    {
        std::filesystem::path path = std::filesystem::u8path(reportPath);
        path.replace_extension(ending);
        return path;
    }

    // On the sender's own thread: the files are read here.
    Package PackageOf(const Job& job, const Address& address, const ReportSender::Destination& destination)
    {
        if (job.reportPath.empty())
        {
            return EventPackage(address, destination.application + "@" + destination.version, destination.environment,
                                TagsOf(job.facts), job.kind, WithoutTheUser(job.text), EndOf(job.logPath));
        }
        const std::string words = EndOf(job.reportPath);
        const std::vector<std::string> lines = LinesOf(words);
        const std::string release =
            destination.application + "@" + VersionOf(lines.empty() ? std::string() : lines.front());
        const std::string name = std::filesystem::u8path(job.reportPath).filename().u8string();
        Tags tags = TagsOf(lines);
        const std::string kind = name.compare(0, 5, "hang-") == 0 ? "hang" : "crash";
        const std::string log = EndOf(BesideReport(job.reportPath, ".log.txt").u8string());
        std::string dump;
        SaveFiles::Read(BesideReport(job.reportPath, ".dmp").u8string(), dump);
        if (dump.empty())
        {
            return EventPackage(address, release, destination.environment, tags, kind, words, log);
        }
        HideTheUser(dump);
        tags.push_back({"kind", kind});
        return MinidumpPackage(address, release, destination.environment, tags, dump, words, log);
    }

    // The answer's number, or 0 with why there was none.
    int Post(Sender& sender, const Address& address, const Package& package, std::string& outWhy)
    {
#ifdef _WIN32
        auto wide = [](const std::string& text)
        {
            return std::filesystem::u8path(text).wstring();
        };
        int status = 0;
        HINTERNET session = WinHttpOpen(L"Ghost Engine", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                        WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET connection = nullptr;
        HINTERNET request = nullptr;
        if (session != nullptr)
        {
            WinHttpSetTimeouts(session, 5000, 5000, 20000, 20000);
            connection = WinHttpConnect(session, wide(address.host).c_str(), static_cast<INTERNET_PORT>(address.port), 0);
        }
        if (connection != nullptr)
        {
            request = WinHttpOpenRequest(connection, L"POST", wide(package.path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, address.isSecure ? WINHTTP_FLAG_SECURE : 0);
        }
        bool isStopping = false;
        {
            std::lock_guard<std::mutex> lock(sender.mutex);
            isStopping = sender.isStopping;
            sender.request = request;
        }
        if (request != nullptr && !isStopping)
        {
            const std::wstring headers = L"Content-Type: " + wide(package.contentType);
            const DWORD size = static_cast<DWORD>(package.body.size());
            DWORD answer = 0;
            DWORD answerSize = sizeof(answer);
            if (WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(-1),
                                   const_cast<char*>(package.body.data()), size, size, 0) != FALSE &&
                WinHttpReceiveResponse(request, nullptr) != FALSE &&
                WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &answer, &answerSize,
                                    WINHTTP_NO_HEADER_INDEX) != FALSE)
            {
                status = static_cast<int>(answer);
            }
        }
        if (status == 0)
        {
            outWhy = isStopping ? "the game ended first" : "Windows' error " + std::to_string(GetLastError());
        }
        {
            // Whoever took it out of there closed it.
            std::lock_guard<std::mutex> lock(sender.mutex);
            request = sender.request;
            sender.request = nullptr;
        }
        for (HINTERNET handle : {request, connection, session})
        {
            if (handle != nullptr)
            {
                WinHttpCloseHandle(handle);
            }
        }
        return status;
#else
        (void)sender;
        (void)address;
        (void)package;
        outWhy = "there is no sending on this system";
        return 0;
#endif
    }

    void SendWhatIsHanded(Sender& sender)
    {
        std::unique_lock<std::mutex> lock(sender.mutex);
        while (true)
        {
            sender.changed.wait(lock, [&sender]()
            {
                return sender.isStopping || !sender.jobs.empty();
            });
            if (sender.isStopping)
            {
                return;
            }
            const Job job = std::move(sender.jobs.front());
            sender.jobs.pop_front();
            sender.isBusy = true;
            lock.unlock();

            const std::string name = job.reportPath.empty()
                                         ? job.kind
                                         : std::filesystem::u8path(job.reportPath).filename().u8string();
            std::string why;
            const int status = Post(sender, sender.address, PackageOf(job, sender.address, sender.destination), why);
            const bool isSent = status >= 200 && status < 300;
            // One it will never take is not offered again either.
            const bool isRefused = status == 400 || status == 413;
            if ((isSent || isRefused) && !job.reportPath.empty())
            {
                std::string markError;
                SaveFiles::WriteAtomically(BesideReport(job.reportPath, ".sent").u8string(), std::string(), 0,
                                           markError);
            }

            lock.lock();
            sender.lines.push_back("[Reports] " + name +
                                   (isSent ? std::string(" was sent.")
                                           : " was not sent: " + (status != 0 ? "the answer was " +
                                                                                    std::to_string(status)
                                                                              : why) + "."));
            sender.progress = isSent ? ReportSender::Progress::Sent : ReportSender::Progress::NotSent;
            sender.isBusy = false;
            sender.changed.notify_all();
        }
    }

    void HandOver(Job job)
    {
        Sender& sender = TheSender();
        {
            std::lock_guard<std::mutex> lock(sender.mutex);
            sender.jobs.push_back(std::move(job));
            sender.progress = ReportSender::Progress::Sending;
        }
        if (!sender.thread.joinable())
        {
            sender.thread = std::thread([&sender]()
            {
                SendWhatIsHanded(sender);
            });
        }
        sender.changed.notify_all();
    }

    void SendRefusal(const std::string& kind, const std::string& text)
    {
        Job job;
        job.kind = kind;
        job.text = text;
        job.logPath = LogService::FilePath();
        job.facts = CrashReports::Facts();
        HandOver(std::move(job));
    }
}

void ReportSender::UseDestination(const Destination& destination)
{
    Sender& sender = TheSender();
    if (sender.thread.joinable())
    {
        return;
    }
    sender.destination = destination;
    sender.isThere = false;
#ifdef _WIN32
    sender.isThere = ReadAddress(destination.address, sender.address);
    if (!sender.isThere && !destination.address.empty())
    {
        std::lock_guard<std::mutex> lock(sender.mutex);
        sender.lines.push_back("[Reports] The manifest's crashReportsTo is no address a report can go to "
                               "(\"https://<key>@<host>/<project>\"): none is sent.");
    }
#endif
}

bool ReportSender::IsThere()
{
    return TheSender().isThere;
}

bool ReportSender::IsUnasked()
{
    return TheSender().isThere && TheSender().destination.isUnasked;
}

void ReportSender::Send(const std::string& reportPath)
{
    if (!IsThere() || reportPath.empty() || WasSent(reportPath))
    {
        return;
    }
    Job job;
    job.reportPath = reportPath;
    HandOver(std::move(job));
}

bool ReportSender::WasSent(const std::string& reportPath)
{
    std::error_code error;
    return !reportPath.empty() && std::filesystem::exists(BesideReport(reportPath, ".sent"), error);
}

ReportSender::Progress ReportSender::Now()
{
    Sender& sender = TheSender();
    std::lock_guard<std::mutex> lock(sender.mutex);
    return sender.progress;
}

void ReportSender::TellOfRefusal(const std::string& kind, const std::string& text)
{
    if (!IsThere())
    {
        SystemDialog::Tell(text);
        return;
    }
    if (IsUnasked())
    {
        // On its way while the box is read.
        SendRefusal(kind, text);
        SystemDialog::Tell(text + "\n\nA report of this goes to the game's makers.");
        WaitUntilSent(kRefusalWaitMilliseconds);
        LogWhatCame();
        return;
    }
    if (!SystemDialog::Ask(text + "\n\nSend a report of this to the game's makers, so that they can mend it? It holds "
                                  "the words above, the game's log, and which Windows and graphics card this computer "
                                  "has."))
    {
        return;
    }
    SendRefusal(kind, text);
    const bool isThrough = WaitUntilSent(kRefusalWaitMilliseconds);
    LogWhatCame();
    SystemDialog::Inform(isThrough && Now() == Progress::Sent
                             ? "The report was sent. Thank you."
                             : "The report could not be sent. Is this computer on the internet?");
}

bool ReportSender::WaitUntilSent(int milliseconds)
{
    Sender& sender = TheSender();
    std::unique_lock<std::mutex> lock(sender.mutex);
    return sender.changed.wait_for(lock, std::chrono::milliseconds(milliseconds), [&sender]()
    {
        return sender.jobs.empty() && !sender.isBusy;
    });
}

void ReportSender::LogWhatCame()
{
    Sender& sender = TheSender();
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(sender.mutex);
        lines.swap(sender.lines);
    }
    for (const std::string& line : lines)
    {
        LogService::Log(line);
    }
}

void ReportSender::Shutdown(int milliseconds)
{
    Sender& sender = TheSender();
    if (!sender.thread.joinable())
    {
        return;
    }
    WaitUntilSent(milliseconds);
    {
        std::lock_guard<std::mutex> lock(sender.mutex);
        sender.isStopping = true;
#ifdef _WIN32
        // Ends the call the thread is in.
        if (sender.request != nullptr)
        {
            WinHttpCloseHandle(sender.request);
            sender.request = nullptr;
        }
#endif
    }
    sender.changed.notify_all();
    sender.thread.join();
    {
        std::lock_guard<std::mutex> lock(sender.mutex);
        sender.isStopping = false;
        sender.jobs.clear();
    }
    LogWhatCame();
}
