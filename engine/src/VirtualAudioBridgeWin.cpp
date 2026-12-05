#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>
#include <timeapi.h>
#include <avrt.h>

#include "scammixer/VirtualAudioBridge.h"
#include "scammixer/DspUtils.h"
#include "scammixer/UsbipProtocol.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace scammixer {

namespace {

constexpr const char* kBusId = "1-1";
constexpr uint32_t kMaxInflightPerEndpoint = 64;

bool SendAll(SOCKET sock, const uint8_t* data, size_t len) noexcept {
    size_t sent = 0;
    while (sent < len) {
        const int chunk = static_cast<int>(std::min<size_t>(len - sent, 65536));
        const int n = send(sock, reinterpret_cast<const char*>(data + sent), chunk, 0);
        if (n <= 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool RecvAll(SOCKET sock, uint8_t* dst, size_t len) noexcept {
    size_t got = 0;
    while (got < len) {
        const int chunk = static_cast<int>(std::min<size_t>(len - got, 65536));
        const int n = recv(sock, reinterpret_cast<char*>(dst + got), chunk, 0);
        if (n <= 0) {
            return false;
        }
        got += static_cast<size_t>(n);
    }
    return true;
}

class BufferedSocketReader {
public:
    explicit BufferedSocketReader(size_t capacity = 65536)
        : buf_(capacity) {}

    bool ReadExact(SOCKET sock, uint8_t* dst, size_t len) noexcept {
        if (len == 0) {
            return true;
        }
        size_t copied = 0;
        const size_t avail = end_ - pos_;
        if (avail > 0) {
            const size_t take = std::min(avail, len);
            std::memcpy(dst, buf_.data() + pos_, take);
            pos_ += take;
            copied += take;
            if (copied == len) {
                if (pos_ == end_) {
                    pos_ = 0;
                    end_ = 0;
                }
                return true;
            }
        }

        pos_ = 0;
        end_ = 0;

        const size_t remaining = len - copied;
        if (remaining >= buf_.size()) {
            return RecvAll(sock, dst + copied, remaining);
        }

        while (end_ < remaining) {
            const int n = recv(
                sock,
                reinterpret_cast<char*>(buf_.data() + end_),
                static_cast<int>(buf_.size() - end_),
                0);
            if (n <= 0) {
                return false;
            }
            end_ += static_cast<size_t>(n);
        }

        std::memcpy(dst + copied, buf_.data(), remaining);
        pos_ = remaining;
        if (pos_ == end_) {
            pos_ = 0;
            end_ = 0;
        }
        return true;
    }

private:
    std::vector<uint8_t> buf_;
    size_t pos_{0};
    size_t end_{0};
};

void CloseSocketAtomic(std::atomic<uintptr_t>& slot) noexcept {
    const uintptr_t raw = slot.exchange(static_cast<uintptr_t>(INVALID_SOCKET), std::memory_order_acq_rel);
    if (raw != static_cast<uintptr_t>(INVALID_SOCKET)) {
        const SOCKET sock = static_cast<SOCKET>(raw);
        shutdown(sock, SD_BOTH);
        closesocket(sock);
    }
}

usbip::ExportedDeviceInfo MakeExportedDeviceInfo() {
    usbip::ExportedDeviceInfo info{};
    info.path = "/sys/devices/platform/scammixer/1-1";
    info.busId = kBusId;
    info.busnum = 1;
    info.devnum = 1;
    info.speed = usbip::kSpeedFull;
    info.idVendor = uac1::kVendorId;
    info.idProduct = uac1::kProductId;
    info.bcdDevice = uac1::kBcdDevice;
    info.deviceClass = 0x00;
    info.deviceSubclass = 0x00;
    info.deviceProtocol = 0x00;
    info.configurationValue = uac1::kConfigurationValue;
    info.numConfigurations = 1;
    info.numInterfaces = uac1::kNumInterfaces;
    return info;
}

std::wstring GetDllDirectory() {
    HMODULE hMod = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&MakeExportedDeviceInfo),
            &hMod) ||
        !hMod) {
        return {};
    }

    std::wstring path(MAX_PATH, L'\0');
    const DWORD len = GetModuleFileNameW(hMod, path.data(), static_cast<DWORD>(path.size()));
    if (len == 0) {
        return {};
    }
    path.resize(len);
    const size_t slash = path.find_last_of(L"\\/");
    return (slash == std::wstring::npos) ? std::wstring{} : path.substr(0, slash);
}

bool FileExistsW(const std::wstring& path) noexcept {
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring FindUsbipExePath() {
    const std::wstring dllDir = GetDllDirectory();
    if (!dllDir.empty()) {
        const std::wstring candidate1 = dllDir + L"\\driver\\usbip.exe";
        if (FileExistsW(candidate1)) {
            return candidate1;
        }
        const std::wstring candidate2 = dllDir + L"\\usbip.exe";
        if (FileExistsW(candidate2)) {
            return candidate2;
        }
    }

    const std::wstring systemFallback = L"C:\\Program Files\\USBip\\usbip.exe";
    if (FileExistsW(systemFallback)) {
        return systemFallback;
    }
    return {};
}

struct ProcessResult {
    bool launched{false};
    DWORD exitCode{1};
    std::string stdOut;
};

ProcessResult RunHiddenProcess(const std::wstring& exePath, const std::wstring& args, DWORD timeoutMs) {
    ProcessResult res{};
    if (exePath.empty()) {
        return res;
    }

    const size_t slash = exePath.find_last_of(L"\\/");
    const std::wstring workDir = (slash == std::wstring::npos) ? std::wstring{} : exePath.substr(0, slash);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0)) {
        return res;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = nullptr;

    std::wstring cmdLine = L"\"" + exePath + L"\" " + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(
        exePath.c_str(),
        cmdBuf.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        workDir.empty() ? nullptr : workDir.c_str(),
        &si,
        &pi);

    CloseHandle(writePipe);
    writePipe = nullptr;

    if (!ok) {
        CloseHandle(readPipe);
        return res;
    }

    res.launched = true;

    const DWORD waitRc = WaitForSingleObject(pi.hProcess, timeoutMs);
    if (waitRc == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
    }
    GetExitCodeProcess(pi.hProcess, &res.exitCode);

    // Drain pipe without blocking
    DWORD avail = 0;
    char buf[1024];
    while (PeekNamedPipe(readPipe, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
        DWORD readBytes = 0;
        const DWORD toRead = std::min<DWORD>(avail, sizeof(buf));
        if (!ReadFile(readPipe, buf, toRead, &readBytes, nullptr) || readBytes == 0) {
            break;
        }
        res.stdOut.append(buf, buf + readBytes);
    }

    CloseHandle(readPipe);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return res;
}

std::vector<int> ParseLocalAttachedPorts(const std::string& portOutput) {
    std::vector<int> ports;
    std::istringstream iss(portOutput);
    std::string line;
    int currentPort = -1;

    while (std::getline(iss, line)) {
        const size_t portPos = line.find("Port ");
        if (portPos != std::string::npos) {
            currentPort = -1;
            const size_t numStart = portPos + 5;
            if (numStart < line.size() && line[numStart] >= '0' && line[numStart] <= '9') {
                currentPort = std::atoi(line.c_str() + numStart);
            }
            continue;
        }

        if (currentPort >= 0 &&
            line.find("127.0.0.1") != std::string::npos &&
            line.find("1-1") != std::string::npos) {
            if (std::find(ports.begin(), ports.end(), currentPort) == ports.end()) {
                ports.push_back(currentPort);
            }
            currentPort = -1;
        }
    }
    return ports;
}

HANDLE CreateHighResTimer() noexcept {
    HANDLE hTimer = CreateWaitableTimerExW(
        nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!hTimer) {
        hTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }
    return hTimer;
}

uint32_t ProcessPlaybackPackets(
    uac1::Uac1Device& device,
    const uint8_t* outData,
    size_t outDataSize,
    std::vector<usbip::IsoPacketDescriptor>& isoPackets) {
    if (isoPackets.empty()) {
        const size_t consumed = device.WritePlaybackPcm(outData, outDataSize);
        return static_cast<uint32_t>(consumed);
    }

    uint32_t totalActual = 0;
    const size_t pktCount = isoPackets.size();
    size_t i = 0;
    while (i < pktCount) {
        auto& firstPkt = isoPackets[i];
        const size_t spanStart = firstPkt.offset;
        if (spanStart > outDataSize || firstPkt.length == 0) {
            firstPkt.actualLength = 0;
            firstPkt.status = usbip::kStatusOk;
            ++i;
            continue;
        }

        size_t spanEnd = std::min<size_t>(spanStart + firstPkt.length, outDataSize);
        size_t j = i + 1;
        while (j < pktCount) {
            const auto& nextPkt = isoPackets[j];
            if (nextPkt.length > 0 &&
                nextPkt.offset == spanEnd &&
                spanEnd + nextPkt.length <= outDataSize) {
                spanEnd += nextPkt.length;
                ++j;
            } else {
                break;
            }
        }

        const size_t spanBytes = spanEnd - spanStart;
        size_t remaining = device.WritePlaybackPcm(outData + spanStart, spanBytes);
        for (size_t k = i; k < j; ++k) {
            const size_t want = std::min<size_t>(isoPackets[k].length, outDataSize - isoPackets[k].offset);
            const size_t written = std::min(want, remaining);
            isoPackets[k].actualLength = static_cast<uint32_t>(written);
            isoPackets[k].status = usbip::kStatusOk;
            totalActual += isoPackets[k].actualLength;
            remaining -= written;
        }
        i = j;
    }
    return totalActual;
}

struct IsoWorkItem {
    usbip::SubmitRequest req{};
    usbip::IsoTimeline::TimePoint deadline{};
    uint32_t playbackActualLength{0};
    bool unlinked{false};
};

class EndpointIsoWorker {
public:
    EndpointIsoWorker(
        SOCKET clientSock,
        uac1::Uac1Device& device,
        std::mutex& sendMutex,
        bool isCapture)
        : clientSock_(clientSock)
        , device_(device)
        , sendMutex_(sendMutex)
        , isCapture_(isCapture)
        , hTimer_(CreateHighResTimer())
        , hCancelEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
        , thread_(&EndpointIsoWorker::Run, this) {}

    ~EndpointIsoWorker() {
        Stop();
        if (hTimer_) {
            CloseHandle(hTimer_);
            hTimer_ = nullptr;
        }
        if (hCancelEvent_) {
            CloseHandle(hCancelEvent_);
            hCancelEvent_ = nullptr;
        }
    }

    IsoWorkItem AcquireItem() {
        std::lock_guard<std::mutex> lock(queueMutex_);
        if (!freeItems_.empty()) {
            IsoWorkItem item = std::move(freeItems_.back());
            freeItems_.pop_back();
            item.req.isoPackets.clear();
            item.req.outData.clear();
            item.playbackActualLength = 0;
            item.unlinked = false;
            return item;
        }
        return IsoWorkItem{};
    }

    bool Enqueue(IsoWorkItem&& item) {
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            if (stopping_.load(std::memory_order_acquire) || queueCount_ >= kMaxInflightPerEndpoint) {
                return false;
            }
            queue_[queueTail_] = std::move(item);
            queueTail_ = (queueTail_ + 1) % kMaxInflightPerEndpoint;
            ++queueCount_;
        }
        cv_.notify_one();
        return true;
    }

    bool TryUnlink(uint32_t sequence) {
        std::lock_guard<std::mutex> lock(queueMutex_);
        for (size_t idx = 0; idx < queueCount_; ++idx) {
            const size_t slot = (queueHead_ + idx) % kMaxInflightPerEndpoint;
            if (queue_[slot].req.header.sequence == sequence) {
                queue_[slot].unlinked = true;
                cv_.notify_one();
                return true;
            }
        }
        if (activeItem_ && activeSeq_ == sequence) {
            activeUnlinked_.store(true, std::memory_order_release);
            if (hCancelEvent_) {
                cancelEventDirty_ = true;
                SetEvent(hCancelEvent_);
            }
            cv_.notify_one();
            return true;
        }
        return false;
    }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            stopping_.store(true, std::memory_order_release);
            if (hCancelEvent_) {
                cancelEventDirty_ = true;
                SetEvent(hCancelEvent_);
            }
        }
        cv_.notify_all();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

private:
    void Run() {
        dsp::EnableAudioThreadDenormalFlush();

        DWORD taskIdx = 0;
        HANDLE hMmcss = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIdx);
        if (hMmcss) {
            AvSetMmThreadPriority(hMmcss, AVRT_PRIORITY_CRITICAL);
        }

        std::vector<uint8_t> captureBuf;
        std::vector<uint8_t> replyBuf;
        captureBuf.reserve(8192);
        replyBuf.reserve(8192);

        while (true) {
            IsoWorkItem item{};
            {
                std::unique_lock<std::mutex> lock(queueMutex_);
                cv_.wait(lock, [&]() {
                    return stopping_.load(std::memory_order_acquire) || queueCount_ > 0;
                });
                if (stopping_.load(std::memory_order_acquire) && queueCount_ == 0) {
                    break;
                }
                item = std::move(queue_[queueHead_]);
                queueHead_ = (queueHead_ + 1) % kMaxInflightPerEndpoint;
                --queueCount_;
                if (item.unlinked || stopping_.load(std::memory_order_acquire)) {
                    if (freeItems_.size() < kMaxInflightPerEndpoint) {
                        freeItems_.push_back(std::move(item));
                    }
                    continue;
                }
                activeSeq_ = item.req.header.sequence;
                activeUnlinked_.store(false, std::memory_order_release);
                activeItem_ = true;
                if (cancelEventDirty_ && hCancelEvent_) {
                    ResetEvent(hCancelEvent_);
                    cancelEventDirty_ = false;
                }
            }

            WaitUntilOrCancelled(item.deadline);

            const bool cancelled = stopping_.load(std::memory_order_acquire) ||
                                   activeUnlinked_.load(std::memory_order_acquire);
            if (!cancelled) {
                if (isCapture_) {
                    ProcessCaptureAndReply(item, captureBuf, replyBuf);
                } else {
                    SendPlaybackReply(item, replyBuf);
                }
            }

            {
                std::lock_guard<std::mutex> lock(queueMutex_);
                activeItem_ = false;
                activeSeq_ = 0;
                if (freeItems_.size() < kMaxInflightPerEndpoint) {
                    freeItems_.push_back(std::move(item));
                }
            }
        }

        if (hMmcss) {
            AvRevertMmThreadCharacteristics(hMmcss);
        }
    }

    void WaitUntilOrCancelled(usbip::IsoTimeline::TimePoint deadline) {
        if (stopping_.load(std::memory_order_acquire) || activeUnlinked_.load(std::memory_order_acquire)) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (deadline <= now) {
            return;
        }
        const auto remainingNs = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count();
        if (hTimer_ && hCancelEvent_) {
            LARGE_INTEGER due{};
            due.QuadPart = -std::max<LONGLONG>(1, static_cast<LONGLONG>(remainingNs / 100));
            if (SetWaitableTimer(hTimer_, &due, 0, nullptr, nullptr, FALSE)) {
                HANDLE handles[2] = {hCancelEvent_, hTimer_};
                const DWORD timeoutMs = static_cast<DWORD>(std::clamp<long long>((remainingNs / 1000000) + 50, 50, 5000));
                WaitForMultipleObjects(2, handles, FALSE, timeoutMs);
                return;
            }
        }
        std::unique_lock<std::mutex> lock(queueMutex_);
        cv_.wait_until(lock, deadline, [&]() {
            return stopping_.load(std::memory_order_acquire) || activeUnlinked_.load(std::memory_order_acquire);
        });
    }

    void SendPlaybackReply(const IsoWorkItem& item, std::vector<uint8_t>& replyBuf) {
        usbip::EncodeRetSubmitInto(
            replyBuf,
            item.req,
            usbip::kStatusOk,
            item.playbackActualLength,
            nullptr,
            0,
            item.req.isoPackets,
            0);
        std::lock_guard<std::mutex> lock(sendMutex_);
        SendAll(clientSock_, replyBuf.data(), replyBuf.size());
    }

    void ProcessCaptureAndReply(
        IsoWorkItem& item,
        std::vector<uint8_t>& captureBuf,
        std::vector<uint8_t>& replyBuf) {
        const size_t payloadLen = usbip::ComputeIsoInPayloadLength(item.req.body, item.req.isoPackets);
        captureBuf.resize(payloadLen);
        if (payloadLen > 0) {
            device_.ReadCapturePcm(captureBuf.data(), payloadLen);
        }
        usbip::MarkIsoPacketsOk(item.req.isoPackets, payloadLen);

        usbip::EncodeRetSubmitInto(
            replyBuf,
            item.req,
            usbip::kStatusOk,
            static_cast<uint32_t>(payloadLen),
            captureBuf.data(),
            payloadLen,
            item.req.isoPackets,
            0);
        std::lock_guard<std::mutex> lock(sendMutex_);
        SendAll(clientSock_, replyBuf.data(), replyBuf.size());
    }

    SOCKET clientSock_;
    uac1::Uac1Device& device_;
    std::mutex& sendMutex_;
    bool isCapture_;

    std::mutex queueMutex_;
    std::condition_variable cv_;
    std::array<IsoWorkItem, kMaxInflightPerEndpoint> queue_{};
    size_t queueHead_{0};
    size_t queueTail_{0};
    size_t queueCount_{0};
    std::vector<IsoWorkItem> freeItems_;
    std::atomic<bool> stopping_{false};
    bool activeItem_{false};
    bool cancelEventDirty_{false};
    uint32_t activeSeq_{0};
    std::atomic<bool> activeUnlinked_{false};
    HANDLE hTimer_{nullptr};
    HANDLE hCancelEvent_{nullptr};
    std::thread thread_;
};

} // namespace

VirtualAudioBridge::~VirtualAudioBridge() {
    Stop();
}

bool VirtualAudioBridge::Start(MixerCore* mixer, uint32_t mixerSampleRate) {
    if (running_.load(std::memory_order_acquire)) {
        device_.BindMixer(mixer);
        device_.ConfigureSampleRate(mixerSampleRate);
        return true;
    }

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }

    SOCKET listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSock == INVALID_SOCKET) {
        WSACleanup();
        return false;
    }

    int opt = 1;
    setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    if (bind(listenSock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(listenSock, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(listenSock);
        WSACleanup();
        return false;
    }

    sockaddr_in bound{};
    int boundLen = sizeof(bound);
    if (getsockname(listenSock, reinterpret_cast<sockaddr*>(&bound), &boundLen) == SOCKET_ERROR) {
        closesocket(listenSock);
        WSACleanup();
        return false;
    }

    const uint16_t port = ntohs(bound.sin_port);
    tcpPort_.store(port, std::memory_order_release);
    listenSocket_.store(static_cast<uintptr_t>(listenSock), std::memory_order_release);

    device_.BindMixer(mixer);
    device_.ConfigureSampleRate(mixerSampleRate);
    device_.ResetSessionState();

    usbipExePath_ = FindUsbipExePath();
    driverToolFound_.store(!usbipExePath_.empty(), std::memory_order_release);

    attached_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    serverThread_ = std::thread(&VirtualAudioBridge::ServerThreadMain, this);
    attachThread_ = std::thread(&VirtualAudioBridge::AttachThreadMain, this);
    return true;
}

void VirtualAudioBridge::UpdateMixerSampleRate(uint32_t mixerSampleRate) {
    device_.ConfigureSampleRate(mixerSampleRate);
}

void VirtualAudioBridge::Stop() {
    const bool wasRunning = running_.exchange(false, std::memory_order_acq_rel);
    if (!wasRunning) {
        return;
    }

    if (!usbipExePath_.empty()) {
        DetachLocalPorts(usbipExePath_);
    }

    CloseSocketAtomic(activeClientSocket_);
    CloseSocketAtomic(listenSocket_);

    if (attachThread_.joinable()) {
        attachThread_.join();
    }
    if (serverThread_.joinable()) {
        serverThread_.join();
    }

    attached_.store(false, std::memory_order_release);
    tcpPort_.store(0, std::memory_order_release);
    device_.ResetSessionState();
    WSACleanup();
}

void VirtualAudioBridge::DetachLocalPorts(const std::wstring& usbipExePath) {
    if (usbipExePath.empty()) {
        return;
    }
    const auto listRes = RunHiddenProcess(usbipExePath, L"port", 5000);
    if (!listRes.launched) {
        return;
    }
    const auto ports = ParseLocalAttachedPorts(listRes.stdOut);
    for (int p : ports) {
        const std::wstring detachArgs = L"detach -p " + std::to_wstring(p);
        RunHiddenProcess(usbipExePath, detachArgs, 5000);
    }
}

void VirtualAudioBridge::AttachThreadMain() {
    if (usbipExePath_.empty()) {
        return;
    }

    // Remove stale USB/IP attachments left over from a prior crash
    DetachLocalPorts(usbipExePath_);

    const uint16_t port = tcpPort_.load(std::memory_order_acquire);
    const std::wstring attachArgs =
        L"--tcp-port " + std::to_wstring(port) + L" attach -r 127.0.0.1 -b 1-1";

    for (int attempt = 0; attempt < 20 && running_.load(std::memory_order_acquire); ++attempt) {
        if (attached_.load(std::memory_order_acquire)) {
            return;
        }
        const auto res = RunHiddenProcess(usbipExePath_, attachArgs, 8000);
        if (res.launched && res.exitCode == 0) {
            return;
        }
        for (int waitSlice = 0; waitSlice < 10 && running_.load(std::memory_order_acquire); ++waitSlice) {
            if (attached_.load(std::memory_order_acquire)) {
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
        }
    }
}

void VirtualAudioBridge::ServerThreadMain() {
    while (running_.load(std::memory_order_acquire)) {
        const SOCKET listenSock = static_cast<SOCKET>(listenSocket_.load(std::memory_order_acquire));
        if (listenSock == INVALID_SOCKET) {
            break;
        }

        SOCKET client = accept(listenSock, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            if (!running_.load(std::memory_order_acquire)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }

        int nodelay = 1;
        setsockopt(client, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));
        int sockBuf = 65536;
        setsockopt(client, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&sockBuf), sizeof(sockBuf));
        setsockopt(client, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&sockBuf), sizeof(sockBuf));

        HandleClientSocket(static_cast<uintptr_t>(client));
    }
}

void VirtualAudioBridge::HandleClientSocket(uintptr_t rawSock) {
    const SOCKET clientSock = static_cast<SOCKET>(rawSock);
    activeClientSocket_.store(rawSock, std::memory_order_release);

    auto closeClient = [&]() {
        uintptr_t expected = rawSock;
        if (activeClientSocket_.compare_exchange_strong(
                expected, static_cast<uintptr_t>(INVALID_SOCKET), std::memory_order_acq_rel)) {
            shutdown(clientSock, SD_BOTH);
            closesocket(clientSock);
        }
    };

    std::array<uint8_t, usbip::kOpHeaderSize> opBuf{};
    if (!RecvAll(clientSock, opBuf.data(), opBuf.size())) {
        closeClient();
        return;
    }

    usbip::OpHeader opHdr{};
    if (!usbip::OpHeader::Decode(opBuf.data(), opBuf.size(), opHdr)) {
        closeClient();
        return;
    }

    const usbip::ExportedDeviceInfo exportInfo = MakeExportedDeviceInfo();

    if (opHdr.code == usbip::kOpReqDevlist) {
        const auto reply = usbip::EncodeDevlistReply({exportInfo});
        SendAll(clientSock, reply.data(), reply.size());
        closeClient();
        return;
    }

    if (opHdr.code != usbip::kOpReqImport) {
        closeClient();
        return;
    }

    std::array<uint8_t, usbip::kBusIdSize> busBuf{};
    if (!RecvAll(clientSock, busBuf.data(), busBuf.size())) {
        closeClient();
        return;
    }

    const std::string requestedBus = usbip::ReadFixedString(busBuf.data(), busBuf.size());
    if (requestedBus != kBusId) {
        const auto errReply = usbip::EncodeImportReply(1, nullptr);
        SendAll(clientSock, errReply.data(), errReply.size());
        closeClient();
        return;
    }

    const auto okReply = usbip::EncodeImportReply(0, &exportInfo);
    if (!SendAll(clientSock, okReply.data(), okReply.size())) {
        closeClient();
        return;
    }

    device_.ResetSessionState();
    attached_.store(true, std::memory_order_release);

    dsp::EnableAudioThreadDenormalFlush();
    timeBeginPeriod(1);

    std::mutex sendMutex;
    usbip::IsoTimeline timeline;

    EndpointIsoWorker playbackWorker(clientSock, device_, sendMutex, false);
    EndpointIsoWorker captureWorker(clientSock, device_, sendMutex, true);

    BufferedSocketReader reader(65536);
    std::array<uint8_t, usbip::kBasicHeaderSize + usbip::kSubmitBodySize> hdrAndBodyBuf{};
    std::vector<uint8_t> outDataScratch;
    std::vector<uint8_t> rawPktsScratch;
    std::vector<uint8_t> ctrlReplyScratch;
    outDataScratch.reserve(8192);
    rawPktsScratch.reserve(512);
    ctrlReplyScratch.reserve(512);

    while (running_.load(std::memory_order_acquire)) {
        if (!reader.ReadExact(clientSock, hdrAndBodyBuf.data(), hdrAndBodyBuf.size())) {
            break;
        }

        usbip::BasicHeader hdr{};
        if (!usbip::BasicHeader::Decode(hdrAndBodyBuf.data(), usbip::kBasicHeaderSize, hdr)) {
            break;
        }
        const uint8_t* bodyPtr = hdrAndBodyBuf.data() + usbip::kBasicHeaderSize;

        if (hdr.command == usbip::kCmdUnlink) {
            // In CMD_UNLINK, bytes 0..3 of the body carry the target sequence number
            const uint32_t targetSeq =
                (static_cast<uint32_t>(bodyPtr[0]) << 24) |
                (static_cast<uint32_t>(bodyPtr[1]) << 16) |
                (static_cast<uint32_t>(bodyPtr[2]) << 8) |
                static_cast<uint32_t>(bodyPtr[3]);

            const bool unlinked = playbackWorker.TryUnlink(targetSeq) || captureWorker.TryUnlink(targetSeq);
            const int32_t unlinkStatus = unlinked ? usbip::kStatusConnReset : usbip::kStatusOk;
            const auto reply = usbip::EncodeRetUnlink(hdr.sequence, unlinkStatus);
            std::lock_guard<std::mutex> lock(sendMutex);
            if (!SendAll(clientSock, reply.data(), reply.size())) {
                break;
            }
            continue;
        }

        if (hdr.command != usbip::kCmdSubmit) {
            break;
        }

        usbip::SubmitBody body{};
        if (!usbip::SubmitBody::Decode(bodyPtr, usbip::kSubmitBodySize, body)) {
            break;
        }
        if (body.transferLength > usbip::kMaxTransferLength ||
            (body.numberOfPackets != usbip::kNoIsoPackets &&
             body.numberOfPackets > usbip::kMaxIsoPackets)) {
            break;
        }

        const bool isCapture =
            (hdr.direction == usbip::kDirectionIn) || ((hdr.ep & 0x80u) != 0);
        const uint32_t epNum = hdr.ep & 0x7Fu;

        size_t outLen = 0;
        if (!isCapture && body.transferLength > 0) {
            outLen = body.transferLength;
            outDataScratch.resize(outLen);
            if (!reader.ReadExact(clientSock, outDataScratch.data(), outLen)) {
                break;
            }
        }

        const bool isIso = body.IsIsochronous();
        if (epNum == 0) {
            usbip::SubmitRequest ctrlReq{};
            ctrlReq.header = hdr;
            ctrlReq.body = body;
            if (isIso) {
                const size_t pktsBytes = body.numberOfPackets * usbip::kIsoPacketSize;
                rawPktsScratch.resize(pktsBytes);
                if (!reader.ReadExact(clientSock, rawPktsScratch.data(), pktsBytes)) {
                    break;
                }
            }

            const auto setup = uac1::SetupPacket::Parse(body.setup.data());
            const auto ctrlRes = device_.HandleControl(
                setup,
                outLen == 0 ? nullptr : outDataScratch.data(),
                outLen);

            const uint32_t actual = isCapture
                ? static_cast<uint32_t>(ctrlRes.data.size())
                : static_cast<uint32_t>(outLen);

            usbip::EncodeRetSubmitInto(
                ctrlReplyScratch,
                ctrlReq,
                ctrlRes.status,
                actual,
                ctrlRes.data.empty() ? nullptr : ctrlRes.data.data(),
                ctrlRes.data.size(),
                {},
                0);
            std::lock_guard<std::mutex> lock(sendMutex);
            if (!SendAll(clientSock, ctrlReplyScratch.data(), ctrlReplyScratch.size())) {
                break;
            }
            continue;
        }

        EndpointIsoWorker& targetWorker = isCapture ? captureWorker : playbackWorker;
        IsoWorkItem work = targetWorker.AcquireItem();
        work.req.header = hdr;
        work.req.body = body;

        if (isIso) {
            const size_t pktsBytes = body.numberOfPackets * usbip::kIsoPacketSize;
            rawPktsScratch.resize(pktsBytes);
            if (!reader.ReadExact(clientSock, rawPktsScratch.data(), pktsBytes)) {
                break;
            }
            work.req.isoPackets.resize(body.numberOfPackets);
            for (uint32_t i = 0; i < body.numberOfPackets; ++i) {
                usbip::IsoPacketDescriptor::Decode(
                    rawPktsScratch.data() + i * usbip::kIsoPacketSize,
                    usbip::kIsoPacketSize,
                    work.req.isoPackets[i]);
            }
        }

        const uint32_t pktCount = isIso ? body.numberOfPackets : 1u;
        work.deadline = timeline.Reserve(epNum, pktCount, std::chrono::steady_clock::now());

        if (!isCapture) {
            // Deliver incoming OUT PCM into MixerCore immediately upon arrival so pipelined USB
            // startup bursts cushion the input ring without inter-URB gaps, while playbackWorker
            // paces RET_SUBMIT completions to the exact USB frame schedule.
            work.playbackActualLength = ProcessPlaybackPackets(
                device_, outDataScratch.data(), outLen, work.req.isoPackets);
        }

        if (!targetWorker.Enqueue(std::move(work))) {
            usbip::MarkIsoPacketsError(work.req.isoPackets, usbip::kStatusPipe);
            usbip::EncodeRetSubmitInto(
                ctrlReplyScratch,
                work.req,
                usbip::kStatusPipe,
                0,
                nullptr,
                0,
                work.req.isoPackets,
                static_cast<uint32_t>(work.req.isoPackets.size()));
            std::lock_guard<std::mutex> lock(sendMutex);
            if (!SendAll(clientSock, ctrlReplyScratch.data(), ctrlReplyScratch.size())) {
                break;
            }
        }
    }

    playbackWorker.Stop();
    captureWorker.Stop();
    timeEndPeriod(1);

    attached_.store(false, std::memory_order_release);
    device_.ResetSessionState();
    closeClient();
}

} // namespace scammixer
