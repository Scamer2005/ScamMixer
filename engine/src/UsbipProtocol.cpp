#include "scammixer/UsbipProtocol.h"

#include <algorithm>
#include <cstring>

namespace scammixer::usbip {

namespace {

void PutU16Be(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void PutU32Be(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void PutI32Be(std::vector<uint8_t>& out, int32_t v) {
    PutU32Be(out, static_cast<uint32_t>(v));
}

void WriteU16Be(uint8_t* dst, uint16_t v) noexcept {
    dst[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[1] = static_cast<uint8_t>(v & 0xFFu);
}

void WriteU32Be(uint8_t* dst, uint32_t v) noexcept {
    dst[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    dst[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    dst[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    dst[3] = static_cast<uint8_t>(v & 0xFFu);
}

uint16_t ReadU16Be(const uint8_t* src) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(src[0]) << 8) | src[1]);
}

uint32_t ReadU32Be(const uint8_t* src) noexcept {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) |
           static_cast<uint32_t>(src[3]);
}

void AppendDeviceInfo(std::vector<uint8_t>& out, const ExportedDeviceInfo& info) {
    const size_t startSize = out.size();
    out.resize(startSize + kPathSize + kBusIdSize, 0);
    std::memcpy(out.data() + startSize, info.path.data(), std::min(info.path.size(), kPathSize - 1));
    std::memcpy(out.data() + startSize + kPathSize, info.busId.data(), std::min(info.busId.size(), kBusIdSize - 1));

    PutU32Be(out, info.busnum);
    PutU32Be(out, info.devnum);
    PutU32Be(out, info.speed);
    PutU16Be(out, info.idVendor);
    PutU16Be(out, info.idProduct);
    PutU16Be(out, info.bcdDevice);
    out.push_back(info.deviceClass);
    out.push_back(info.deviceSubclass);
    out.push_back(info.deviceProtocol);
    out.push_back(info.configurationValue);
    out.push_back(info.numConfigurations);
    out.push_back(info.numInterfaces);
}

} // namespace

std::array<uint8_t, kOpHeaderSize> OpHeader::Encode() const noexcept {
    std::array<uint8_t, kOpHeaderSize> b{};
    WriteU16Be(b.data() + 0, version);
    WriteU16Be(b.data() + 2, code);
    WriteU32Be(b.data() + 4, status);
    return b;
}

bool OpHeader::Decode(const uint8_t* data, size_t len, OpHeader& out) noexcept {
    if (!data || len < kOpHeaderSize) return false;
    out.version = ReadU16Be(data + 0);
    out.code = ReadU16Be(data + 2);
    out.status = ReadU32Be(data + 4);
    return true;
}

std::array<uint8_t, kBasicHeaderSize> BasicHeader::Encode() const noexcept {
    std::array<uint8_t, kBasicHeaderSize> b{};
    WriteU32Be(b.data() + 0, command);
    WriteU32Be(b.data() + 4, sequence);
    WriteU32Be(b.data() + 8, devid);
    WriteU32Be(b.data() + 12, direction);
    WriteU32Be(b.data() + 16, ep);
    return b;
}

bool BasicHeader::Decode(const uint8_t* data, size_t len, BasicHeader& out) noexcept {
    if (!data || len < kBasicHeaderSize) return false;
    out.command = ReadU32Be(data + 0);
    out.sequence = ReadU32Be(data + 4);
    out.devid = ReadU32Be(data + 8);
    out.direction = ReadU32Be(data + 12);
    out.ep = ReadU32Be(data + 16);
    return true;
}

bool SubmitBody::Decode(const uint8_t* data, size_t len, SubmitBody& out) noexcept {
    if (!data || len < kSubmitBodySize) return false;
    out.transferFlags = ReadU32Be(data + 0);
    out.transferLength = ReadU32Be(data + 4);
    out.startFrame = ReadU32Be(data + 8);
    out.numberOfPackets = ReadU32Be(data + 12);
    out.interval = ReadU32Be(data + 16);
    std::memcpy(out.setup.data(), data + 20, 8);
    return true;
}

std::array<uint8_t, kIsoPacketSize> IsoPacketDescriptor::Encode() const noexcept {
    std::array<uint8_t, kIsoPacketSize> b{};
    WriteU32Be(b.data() + 0, offset);
    WriteU32Be(b.data() + 4, length);
    WriteU32Be(b.data() + 8, actualLength);
    WriteU32Be(b.data() + 12, static_cast<uint32_t>(status));
    return b;
}

bool IsoPacketDescriptor::Decode(const uint8_t* data, size_t len, IsoPacketDescriptor& out) noexcept {
    if (!data || len < kIsoPacketSize) return false;
    out.offset = ReadU32Be(data + 0);
    out.length = ReadU32Be(data + 4);
    out.actualLength = ReadU32Be(data + 8);
    out.status = static_cast<int32_t>(ReadU32Be(data + 12));
    return true;
}

std::vector<uint8_t> EncodeDevlistReply(const std::vector<ExportedDeviceInfo>& devices) {
    std::vector<uint8_t> frame;
    frame.reserve(kOpHeaderSize + 4 + devices.size() * (kDeviceInfoSize + 12));

    const auto hdr = OpHeader{kProtocolVersion, kOpRepDevlist, 0}.Encode();
    frame.insert(frame.end(), hdr.begin(), hdr.end());
    PutU32Be(frame, static_cast<uint32_t>(devices.size()));

    constexpr std::array<std::array<uint8_t, 4>, 3> kUac1Interfaces{{
        {0x01, 0x01, 0x00, 0x00}, // AudioControl
        {0x01, 0x02, 0x00, 0x00}, // AudioStreaming Playback
        {0x01, 0x02, 0x00, 0x00}, // AudioStreaming Capture
    }};

    for (const auto& d : devices) {
        AppendDeviceInfo(frame, d);
        for (const auto& iface : kUac1Interfaces) {
            frame.insert(frame.end(), iface.begin(), iface.end());
        }
    }
    return frame;
}

std::vector<uint8_t> EncodeImportReply(uint32_t status, const ExportedDeviceInfo* device) {
    std::vector<uint8_t> frame;
    frame.reserve(kOpHeaderSize + (status == 0 && device ? kDeviceInfoSize : 0));
    const auto hdr = OpHeader{kProtocolVersion, kOpRepImport, status}.Encode();
    frame.insert(frame.end(), hdr.begin(), hdr.end());
    if (status == 0 && device) {
        AppendDeviceInfo(frame, *device);
    }
    return frame;
}

void EncodeRetSubmitInto(
    std::vector<uint8_t>& frame,
    const SubmitRequest& req,
    int32_t status,
    uint32_t actualLength,
    const uint8_t* inData,
    size_t inLen,
    const std::vector<IsoPacketDescriptor>& packets,
    uint32_t errorCount) {
    const bool isIso = req.IsIsochronous();
    const uint32_t outActual = (status == kStatusOk) ? actualLength : 0u;
    const size_t dataBytes = (status == kStatusOk && inData) ? inLen : 0u;
    const uint32_t startFrame = isIso ? req.body.startFrame : 0u;
    const uint32_t numPackets = isIso ? static_cast<uint32_t>(packets.size()) : kNoIsoPackets;
    const size_t isoBytes = isIso ? packets.size() * kIsoPacketSize : 0u;
    const size_t totalBytes = kRetHeaderSize + dataBytes + isoBytes;

    frame.resize(totalBytes);
    uint8_t* p = frame.data();

    // BasicHeader (20 bytes)
    WriteU32Be(p + 0, kRetSubmit);
    WriteU32Be(p + 4, req.header.sequence);
    std::memset(p + 8, 0, 12);

    // RetSubmit body (28 bytes)
    WriteU32Be(p + 20, static_cast<uint32_t>(status));
    WriteU32Be(p + 24, outActual);
    WriteU32Be(p + 28, startFrame);
    WriteU32Be(p + 32, numPackets);
    WriteU32Be(p + 36, errorCount);
    std::memset(p + 40, 0, 8);

    size_t cursor = kRetHeaderSize;
    if (dataBytes > 0) {
        std::memcpy(p + cursor, inData, dataBytes);
        cursor += dataBytes;
    }
    if (isIso) {
        for (const auto& pkt : packets) {
            WriteU32Be(p + cursor + 0, pkt.offset);
            WriteU32Be(p + cursor + 4, pkt.length);
            WriteU32Be(p + cursor + 8, pkt.actualLength);
            WriteU32Be(p + cursor + 12, static_cast<uint32_t>(pkt.status));
            cursor += kIsoPacketSize;
        }
    }
}

std::vector<uint8_t> EncodeRetSubmit(
    const SubmitRequest& req,
    int32_t status,
    uint32_t actualLength,
    const uint8_t* inData,
    size_t inLen,
    const std::vector<IsoPacketDescriptor>& packets,
    uint32_t errorCount) {
    std::vector<uint8_t> frame;
    EncodeRetSubmitInto(frame, req, status, actualLength, inData, inLen, packets, errorCount);
    return frame;
}

std::vector<uint8_t> EncodeRetUnlink(uint32_t sequence, int32_t status) {
    std::vector<uint8_t> frame;
    frame.reserve(kRetUnlinkSize);
    const auto hdr = BasicHeader{kRetUnlink, sequence, 0, 0, 0}.Encode();
    frame.insert(frame.end(), hdr.begin(), hdr.end());
    PutI32Be(frame, status);
    frame.resize(kRetUnlinkSize, 0);
    return frame;
}

void MarkIsoPacketsOk(std::vector<IsoPacketDescriptor>& packets, size_t actualTotal) noexcept {
    size_t remaining = actualTotal;
    for (auto& p : packets) {
        p.status = kStatusOk;
        const size_t take = std::min<size_t>(p.length, remaining);
        p.actualLength = static_cast<uint32_t>(take);
        remaining -= take;
    }
}

void MarkIsoPacketsError(std::vector<IsoPacketDescriptor>& packets, int32_t status) noexcept {
    for (auto& p : packets) {
        p.actualLength = 0;
        p.status = status;
    }
}

size_t ComputeIsoInPayloadLength(const SubmitBody& body, const std::vector<IsoPacketDescriptor>& packets) noexcept {
    uint64_t total = 0;
    if (packets.empty()) {
        total = body.transferLength;
    } else {
        for (const auto& p : packets) {
            total += p.length;
        }
        if (body.transferLength > 0) {
            total = std::min<uint64_t>(total, body.transferLength);
        }
    }
    return static_cast<size_t>(std::min<uint64_t>(total, kMaxTransferLength));
}

std::string ReadFixedString(const uint8_t* buf, size_t len) {
    if (!buf || len == 0) return {};
    size_t actual = 0;
    while (actual < len && buf[actual] != 0) {
        ++actual;
    }
    return std::string(reinterpret_cast<const char*>(buf), actual);
}

IsoTimeline::TimePoint IsoTimeline::Reserve(uint32_t endpoint, uint32_t packets, TimePoint now) noexcept {
    const uint64_t ms = std::clamp<uint64_t>(packets, 1, 250);
    const auto duration = std::chrono::milliseconds(ms);
    const size_t slot = static_cast<size_t>(endpoint & 0x0Fu);
    const TimePoint prev = nextDeadline_[slot];
    const TimePoint base = (prev > now) ? prev : now;
    const TimePoint deadline = base + duration;
    nextDeadline_[slot] = deadline;
    return deadline;
}

} // namespace scammixer::usbip
