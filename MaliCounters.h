#pragma once

// Reads a Mali GPU's hardware counters through Arm's kernel driver (kbase,
// /dev/mali0) on Linux: how busy each part of the GPU was between two
// samples. Our own reader of the driver's interface, for the GPUs whose
// counter layout it knows (MaliCounterLayout); elsewhere Open() says why not.
//
// Counters cover the whole GPU, every process using it, as the driver keeps
// them.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace DekiMali
{

/// The four kinds of counter block a job-manager Mali has. A sample adds up
/// the blocks of a kind (one per shader core, one per L2 slice).
enum class MaliBlock : uint8_t
{
    FrontEnd,
    Tiler,
    Memory,
    Core,
};

/// What the counters counted between two samples, by block kind and slot.
struct MaliSample
{
    static constexpr int kSlots = 64;
    uint64_t nanoseconds = 0;  // between this sample and the one before
    uint64_t values[4][kSlots] = {};

    uint64_t At(MaliBlock block, int slot) const { return values[static_cast<int>(block)][slot]; }
};

/// The GPU as the driver's properties describe it: what a sample's layout
/// depends on.
struct MaliGpu
{
    uint32_t productId = 0;  // GPU_ID >> 16
    uint64_t coreMask = 0;   // a bit for each shader core there is
    int l2Slices = 1;
    uint32_t busBytes = 16;
};

// What the reader makes of the driver's bytes, apart from the driver so it
// can be checked off a Mali.

/// Reads the properties the driver packs as (key, value) pairs into `gpu`.
/// False when they make no sense: no product id, no shader core.
bool ReadMaliProperties(const uint8_t* bytes, size_t size, MaliGpu& gpu);

/// Adds the counters of one dump, `size` bytes laid out for `gpu`, to `out`.
void AddMaliDump(const uint8_t* dump, size_t size, const MaliGpu& gpu, MaliSample& out);

class MaliCounterReader
{
public:
    MaliCounterReader() = default;
    ~MaliCounterReader() { Close(); }
    MaliCounterReader(const MaliCounterReader&) = delete;
    MaliCounterReader& operator=(const MaliCounterReader&) = delete;

    /// Opens the driver and starts counting. False, with why in `error`,
    /// where there is no Mali, its driver is not one this reads, or no
    /// counters are allowed.
    bool Open(std::string& error);
    void Close();
    bool IsOpen() const { return m_Reader >= 0; }

    /// What was counted since the last Sample() (or Open()). False when the
    /// driver gave nothing.
    bool Sample(MaliSample& out);

    /// The GPU's product id (GPU_ID >> 16): 0x7093 is a Mali-G31.
    uint32_t ProductId() const { return m_Gpu.productId; }
    /// "Mali-G31", or empty for a GPU this does not name.
    const char* Name() const;
    int Cores() const { return m_Cores; }
    /// Bytes the GPU moves to or from memory in one beat of its bus.
    uint32_t BusBytes() const { return m_Gpu.busBytes; }
    /// The kernel driver's interface version, "11.17".
    std::string DriverVersion() const;

private:
    bool ReadProperties(std::string& error);

    int m_Device = -1;
    int m_Reader = -1;
    void* m_Buffers = nullptr;
    size_t m_MappedBytes = 0;
    uint32_t m_BufferBytes = 0;
    uint32_t m_BufferCount = 0;
    uint64_t m_LastTimestamp = 0;

    uint16_t m_Major = 0;
    uint16_t m_Minor = 0;
    MaliGpu m_Gpu;
    int m_Cores = 0;
};

}  // namespace DekiMali
