#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace scammixer::usbip {

inline constexpr uint16_t kProtocolVersion = 0x0111;
inline constexpr uint16_t kOpReqDevlist = 0x8005;
inline constexpr uint16_t kOpRepDevlist = 0x0005;
inline constexpr uint16_t kOpReqImport = 0x8003;
inline constexpr uint16_t kOpRepImport = 0x0003;

inline constexpr uint32_t kCmdSubmit = 0x00000001u;
inline constexpr uint32_t kCmdUnlink = 0x00000002u;
inline constexpr uint32_t kRetSubmit = 0x00000003u;
inline constexpr uint32_t kRetUnlink = 0x00000004u;

inline constexpr uint32_t kDirectionOut = 0;
inline constexpr uint32_t kDirectionIn = 1;
inline constexpr uint32_t kSpeedFull = 2;
inline constexpr uint32_t kNoIsoPackets = 0xFFFFFFFFu;

inline constexpr int32_t kStatusOk = 0;
inline constexpr int32_t kStatusPipe = -32;
inline constexpr int32_t kStatusConnReset = -104;

inline constexpr uint32_t kMaxTransferLength = 16u * 1024u * 1024u;
inline constexpr uint32_t kMaxIsoPackets = 4096u;

inline constexpr size_t kOpHeaderSize = 8;
inline constexpr size_t kBasicHeaderSize = 20;
inline constexpr size_t kSubmitBodySize = 28;
inline constexpr size_t kIsoPacketSize = 16;
inline constexpr size_t kRetHeaderSize = 48;
inline constexpr size_t kRetUnlinkSize = 48;
inline constexpr size_t kPathSize = 256;
inline constexpr size_t kBusIdSize = 32;
inline constexpr size_t kDeviceInfoSize = 312;

struct OpHeader {
    uint16_t version{kProtocolVersion};
    uint16_t code{0};
    uint32_t status{0};

    [[nodiscard]] std::array<uint8_t, kOpHeaderSize> Encode() const noexcept;
    static bool Decode(const uint8_t* data, size_t len, OpHeader& out) noexcept;
};

struct BasicHeader {
    uint32_t command{0};
    uint32_t sequence{0};
    uint32_t devid{0};
    uint32_t direction{0};
    uint32_t ep{0};

    [[nodiscard]] std::array<uint8_t, kBasicHeaderSize> Encode() const noexcept;
    static bool Decode(const uint8_t* data, size_t len, BasicHeader& out) noexcept;
};

struct SubmitBody {
    uint32_t transferFlags{0};
    uint32_t transferLength{0};
    uint32_t startFrame{0};
    uint32_t numberOfPackets{kNoIsoPackets};
    uint32_t interval{0};
    std::array<uint8_t, 8> setup{};

    [[nodiscard]] bool IsIsochronous() const noexcept {
        return numberOfPackets != kNoIsoPackets && numberOfPackets != 0;
    }
    static bool Decode(const uint8_t* data, size_t len, SubmitBody& out) noexcept;
};

struct IsoPacketDescriptor {
    uint32_t offset{0};
    uint32_t length{0};
    uint32_t actualLength{0};
    int32_t status{0};

    [[nodiscard]] std::array<uint8_t, kIsoPacketSize> Encode() const noexcept;
    static bool Decode(const uint8_t* data, size_t len, IsoPacketDescriptor& out) noexcept;
};

struct SubmitRequest {
    BasicHeader header{};
    SubmitBody body{};
    std::vector<uint8_t> outData;
    std::vector<IsoPacketDescriptor> isoPackets;

    [[nodiscard]] bool IsIsochronous() const noexcept { return body.IsIsochronous(); }
    [[nodiscard]] uint32_t EndpointNumber() const noexcept { return header.ep & 0x7Fu; }
    [[nodiscard]] uint32_t EffectiveDirection() const noexcept {
        return (header.direction == kDirectionIn || (header.ep & 0x80u) != 0)
            ? kDirectionIn
            : kDirectionOut;
    }
};

struct ExportedDeviceInfo {
    std::string path{"/sys/devices/platform/scammixer/1-1"};
    std::string busId{"1-1"};
    uint32_t busnum{1};
    uint32_t devnum{1};
    uint32_t speed{kSpeedFull};
    uint16_t idVendor{0xFFFF};
    uint16_t idProduct{0xCA01};
    uint16_t bcdDevice{0x0100};
    uint8_t deviceClass{0};
    uint8_t deviceSubclass{0};
    uint8_t deviceProtocol{0};
    uint8_t configurationValue{1};
    uint8_t numConfigurations{1};
    uint8_t numInterfaces{3};
};

std::vector<uint8_t> EncodeDevlistReply(const std::vector<ExportedDeviceInfo>& devices);
std::vector<uint8_t> EncodeImportReply(uint32_t status, const ExportedDeviceInfo* device);
void EncodeRetSubmitInto(
    std::vector<uint8_t>& outFrame,
    const SubmitRequest& req,
    int32_t status,
    uint32_t actualLength,
    const uint8_t* inData,
    size_t inLen,
    const std::vector<IsoPacketDescriptor>& packets,
    uint32_t errorCount);
std::vector<uint8_t> EncodeRetSubmit(
    const SubmitRequest& req,
    int32_t status,
    uint32_t actualLength,
    const uint8_t* inData,
    size_t inLen,
    const std::vector<IsoPacketDescriptor>& packets,
    uint32_t errorCount);
std::vector<uint8_t> EncodeRetUnlink(uint32_t sequence, int32_t status);

void MarkIsoPacketsOk(std::vector<IsoPacketDescriptor>& packets, size_t actualTotal) noexcept;
void MarkIsoPacketsError(std::vector<IsoPacketDescriptor>& packets, int32_t status) noexcept;
size_t ComputeIsoInPayloadLength(const SubmitBody& body, const std::vector<IsoPacketDescriptor>& packets) noexcept;
std::string ReadFixedString(const uint8_t* buf, size_t len);

// Per-endpoint isochronous frame timeline so batched Windows URBs pace at exact 1ms/packet real-time cadence.
class IsoTimeline {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    TimePoint Reserve(uint32_t endpoint, uint32_t packets, TimePoint now) noexcept;
    void Reset() noexcept { nextDeadline_.fill(TimePoint{}); }

private:
    std::array<TimePoint, 16> nextDeadline_{};
};

} // namespace scammixer::usbip
