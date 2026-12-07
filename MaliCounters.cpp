#include "MaliCounters.h"

#include <cstring>

// The driver's interface, as Arm's kernel driver (kbase, job manager, the
// interface since r21 and its 11.x versions before) defines it:
// - /dev/mali0 takes a version check first, then flags, before anything else;
// - its properties come as packed (key, value) pairs, the key's low two bits
//   giving the value's size;
// - a counter reader is a file of its own with buffers mapped from it: a dump
//   fills one, which is taken, read and given back;
// - a buffer holds 64 32-bit counters a block: the front end, the tiler, an
//   L2 slice each, then a shader core each at its bit in the core mask. The
//   first four of a block are its header, not counters.

namespace DekiMali
{
namespace
{

// Property ids (the key without its size bits).
constexpr uint32_t kPropL2Slices = 15;
constexpr uint32_t kPropShaderPresent = 25;
constexpr uint32_t kPropL2Features = 29;
constexpr uint32_t kPropGpuId = 55;

constexpr uint32_t kBlockBytes = MaliSample::kSlots * sizeof(uint32_t);
constexpr int kHeaderSlots = 4;

}  // namespace

bool ReadMaliProperties(const uint8_t* bytes, size_t size, MaliGpu& gpu)
{
    size_t at = 0;
    while (at + 4 <= size)
    {
        uint32_t key;
        std::memcpy(&key, bytes + at, 4);
        at += 4;
        const size_t width = size_t{ 1 } << (key & 3);
        if (at + width > size)
        {
            break;
        }
        uint64_t value = 0;
        std::memcpy(&value, bytes + at, width);  // little-endian, as the driver packs it
        at += width;
        switch (key >> 2)
        {
            case kPropGpuId: gpu.productId = static_cast<uint32_t>(value >> 16); break;
            case kPropShaderPresent: gpu.coreMask = value; break;
            case kPropL2Slices: gpu.l2Slices = static_cast<int>(value); break;
            case kPropL2Features:
                // log2 of the bus width in bits, in the top byte.
                gpu.busBytes = (1u << ((value >> 24) & 0xFF)) / 8;
                break;
            default: break;
        }
    }
    return gpu.productId != 0 && gpu.coreMask != 0 && gpu.l2Slices > 0;
}

void AddMaliDump(const uint8_t* dump, size_t size, const MaliGpu& gpu, MaliSample& out)
{
    auto add = [&out, dump, size](MaliBlock block, size_t offset)
    {
        if (offset + kBlockBytes > size)
        {
            return;
        }
        const uint32_t* counters = reinterpret_cast<const uint32_t*>(dump + offset);
        for (int slot = kHeaderSlots; slot < MaliSample::kSlots; ++slot)
        {
            out.values[static_cast<int>(block)][slot] += counters[slot];
        }
    };
    add(MaliBlock::FrontEnd, 0);
    add(MaliBlock::Tiler, kBlockBytes);
    for (int slice = 0; slice < gpu.l2Slices; ++slice)
    {
        add(MaliBlock::Memory, kBlockBytes * static_cast<size_t>(2 + slice));
    }
    const size_t cores = kBlockBytes * static_cast<size_t>(2 + gpu.l2Slices);
    for (int bit = 0; bit < 64; ++bit)
    {
        if (gpu.coreMask & (uint64_t{ 1 } << bit))
        {
            add(MaliBlock::Core, cores + kBlockBytes * static_cast<size_t>(bit));
        }
    }
}

}  // namespace DekiMali

#if defined(__linux__) && !defined(DEKI_EDITOR)

#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>

namespace DekiMali
{
namespace
{

struct VersionCheck
{
    uint16_t major;
    uint16_t minor;
};

struct SetFlags
{
    uint32_t createFlags;
};

struct GetGpuProps
{
    uint64_t buffer;
    uint32_t size;
    uint32_t flags;
};

struct ReaderSetup
{
    uint32_t bufferCount;
    uint32_t frontEnd;  // which counters each kind of block counts: all
    uint32_t core;
    uint32_t tiler;
    uint32_t memory;
};

struct ReaderMetadata
{
    uint64_t timestamp;
    uint32_t eventId;
    uint32_t bufferIndex;
};

constexpr unsigned long kVersionCheck = _IOWR(0x80, 0x0, VersionCheck);
constexpr unsigned long kSetFlags = _IOW(0x80, 0x1, SetFlags);
constexpr unsigned long kGetGpuProps = _IOW(0x80, 0x3, GetGpuProps);
constexpr unsigned long kReaderSetup = _IOW(0x80, 0x8, ReaderSetup);

constexpr unsigned long kGetBufferSize = _IOR(0xBE, 0x01, uint32_t);
constexpr unsigned long kDump = _IOW(0xBE, 0x10, uint32_t);
constexpr unsigned long kGetBuffer = _IOR(0xBE, 0x20, ReaderMetadata);
constexpr unsigned long kPutBuffer = _IOW(0xBE, 0x21, ReaderMetadata);

// A context made only to read counters: it submits no work.
constexpr uint32_t kSystemMonitor = 1u << 1;

struct KnownGpu
{
    uint32_t productId;
    const char* name;
};

// The GPUs whose counter layout MaliCounterLayout knows.
constexpr KnownGpu kKnownGpus[] = {
    { 0x7093, "Mali-G31" },
};

}  // namespace

const char* MaliCounterReader::Name() const
{
    for (const KnownGpu& gpu : kKnownGpus)
    {
        if (gpu.productId == m_Gpu.productId)
        {
            return gpu.name;
        }
    }
    return "";
}

std::string MaliCounterReader::DriverVersion() const
{
    return std::to_string(m_Major) + "." + std::to_string(m_Minor);
}

bool MaliCounterReader::ReadProperties(std::string& error)
{
    GetGpuProps ask{};
    const int size = ioctl(m_Device, kGetGpuProps, &ask);
    if (size <= 0)
    {
        error = "the driver gives no GPU properties";
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    ask.buffer = reinterpret_cast<uintptr_t>(bytes.data());
    ask.size = static_cast<uint32_t>(bytes.size());
    if (ioctl(m_Device, kGetGpuProps, &ask) < 0)
    {
        error = "the driver gives no GPU properties";
        return false;
    }
    if (!ReadMaliProperties(bytes.data(), bytes.size(), m_Gpu))
    {
        error = "the driver's GPU properties make no sense";
        return false;
    }
    m_Cores = __builtin_popcountll(m_Gpu.coreMask);
    return true;
}

bool MaliCounterReader::Open(std::string& error)
{
    Close();
    m_Device = open("/dev/mali0", O_RDWR | O_CLOEXEC);
    if (m_Device < 0)
    {
        error = std::string("no Mali driver here (/dev/mali0: ") + std::strerror(errno) + ")";
        return false;
    }
    VersionCheck version{};
    if (ioctl(m_Device, kVersionCheck, &version) < 0 || version.major != 11)
    {
        error = "the Mali driver's interface is not one this reads (job manager 11.x)";
        Close();
        return false;
    }
    m_Major = version.major;
    m_Minor = version.minor;
    // Fails harmlessly where the context is set up already.
    SetFlags flags{ kSystemMonitor };
    ioctl(m_Device, kSetFlags, &flags);
    if (!ReadProperties(error))
    {
        Close();
        return false;
    }
    if (Name()[0] == '\0')
    {
        char id[64];
        std::snprintf(id, sizeof(id), "this Mali (product 0x%04x)", m_Gpu.productId);
        error = std::string(id) + " is not one whose counters deki-mali knows yet";
        Close();
        return false;
    }

    ReaderSetup setup{ 0, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu };
    for (setup.bufferCount = 16; setup.bufferCount > 1; setup.bufferCount /= 2)
    {
        m_Reader = ioctl(m_Device, kReaderSetup, &setup);
        if (m_Reader >= 0 || errno != ENOMEM)
        {
            break;
        }
    }
    if (m_Reader < 0)
    {
        error = std::string("the driver gives no counter reader (") + std::strerror(errno) + ")";
        Close();
        return false;
    }
    m_BufferCount = setup.bufferCount;
    if (ioctl(m_Reader, kGetBufferSize, &m_BufferBytes) < 0 ||
        m_BufferBytes < kBlockBytes * static_cast<uint32_t>(2 + m_Gpu.l2Slices))
    {
        error = "the counter reader's buffers are too small";
        Close();
        return false;
    }
    m_MappedBytes = static_cast<size_t>(m_BufferBytes) * m_BufferCount;
    m_Buffers = mmap(nullptr, m_MappedBytes, PROT_READ, MAP_PRIVATE, m_Reader, 0);
    if (m_Buffers == MAP_FAILED)
    {
        m_Buffers = nullptr;
        error = std::string("the counter buffers do not map (") + std::strerror(errno) + ")";
        Close();
        return false;
    }
    // A first sample, so the next counts from now.
    MaliSample discard;
    m_LastTimestamp = 0;
    Sample(discard);
    return true;
}

void MaliCounterReader::Close()
{
    if (m_Buffers)
    {
        munmap(m_Buffers, m_MappedBytes);
        m_Buffers = nullptr;
    }
    if (m_Reader >= 0)
    {
        close(m_Reader);
        m_Reader = -1;
    }
    if (m_Device >= 0)
    {
        close(m_Device);
        m_Device = -1;
    }
}

bool MaliCounterReader::Sample(MaliSample& out)
{
    if (m_Reader < 0)
    {
        return false;
    }
    uint32_t unused = 0;
    if (ioctl(m_Reader, kDump, &unused) < 0)
    {
        return false;
    }
    ReaderMetadata meta{};
    if (ioctl(m_Reader, kGetBuffer, &meta) < 0)
    {
        return false;
    }
    out = MaliSample{};
    if (meta.bufferIndex < m_BufferCount)
    {
        AddMaliDump(static_cast<const uint8_t*>(m_Buffers) + static_cast<size_t>(meta.bufferIndex) * m_BufferBytes,
                    m_BufferBytes, m_Gpu, out);
    }
    out.nanoseconds = m_LastTimestamp != 0 && meta.timestamp > m_LastTimestamp ? meta.timestamp - m_LastTimestamp : 0;
    m_LastTimestamp = meta.timestamp;
    ioctl(m_Reader, kPutBuffer, &meta);
    return true;
}

}  // namespace DekiMali

#else

namespace DekiMali
{

bool MaliCounterReader::Open(std::string& error)
{
    error = "Mali counters are read on Linux, through the Mali driver";
    return false;
}

void MaliCounterReader::Close()
{
}

bool MaliCounterReader::Sample(MaliSample&)
{
    return false;
}

const char* MaliCounterReader::Name() const
{
    return "";
}

std::string MaliCounterReader::DriverVersion() const
{
    return "";
}

bool MaliCounterReader::ReadProperties(std::string&)
{
    return false;
}

}  // namespace DekiMali

#endif
