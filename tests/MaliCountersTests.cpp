// What the counter reader makes of the Mali driver's bytes, off a Mali: the
// GPU's properties as the driver packs them, and where each block of a
// counter dump is and what kind it counts as.
//
// The driver itself is only there on the board, so these feed the bytes it
// would give. A mistake here shows on the board as a GPU refused, or as
// counters that are plausible but belong to another block or another core.

#include <gtest/gtest.h>

#include "MaliCounters.h"

#include <cstring>
#include <vector>

using namespace DekiMali;

namespace
{

// The driver's property ids and the size codes in a key's low two bits.
constexpr uint32_t kL2Slices = 15;
constexpr uint32_t kShaderPresent = 25;
constexpr uint32_t kL2Features = 29;
constexpr uint32_t kGpuId = 55;
constexpr uint32_t kVersionStatus = 2;  // one the reader has no use for
enum Size : uint32_t
{
    U8 = 0,
    U16 = 1,
    U32 = 2,
    U64 = 3,
};

// Appends a property as the driver packs it: the id over the size code, then
// the value in as many bytes as the code says, little-endian.
void Put(std::vector<uint8_t>& bytes, uint32_t id, Size size, uint64_t value)
{
    const uint32_t key = id << 2 | size;
    const uint8_t* k = reinterpret_cast<const uint8_t*>(&key);
    bytes.insert(bytes.end(), k, k + 4);
    const uint8_t* v = reinterpret_cast<const uint8_t*>(&value);
    bytes.insert(bytes.end(), v, v + (size_t{ 1 } << size));
}

constexpr size_t kBlockWords = MaliSample::kSlots;

// A counter dump of `blocks` blocks, every counter 0.
std::vector<uint32_t> Dump(size_t blocks)
{
    return std::vector<uint32_t>(blocks * kBlockWords, 0);
}

uint32_t& Counter(std::vector<uint32_t>& dump, size_t block, int slot)
{
    return dump[block * kBlockWords + slot];
}

const uint8_t* Bytes(const std::vector<uint32_t>& dump)
{
    return reinterpret_cast<const uint8_t*>(dump.data());
}

}  // namespace

// Each property is as wide as its key says. Reading one at the wrong width
// puts every property after it out of step, so the GPU id lands in the core
// mask or the board's Mali is not recognised. The values are a Mali-G31's,
// with its bus made 64 bits so the width does not match the default.
TEST(MaliProperties, EachIsReadAtTheWidthItsKeyGives)
{
    std::vector<uint8_t> bytes;
    Put(bytes, kVersionStatus, U8, 0x1);
    Put(bytes, kGpuId, U32, 0x70930010);
    Put(bytes, kShaderPresent, U64, 0x0000010000000003ull);
    Put(bytes, kL2Slices, U16, 2);
    Put(bytes, kL2Features, U32, 0x06130206);  // log2 of the bus's bits, 64, in the top byte

    MaliGpu gpu;
    ASSERT_TRUE(ReadMaliProperties(bytes.data(), bytes.size(), gpu));
    EXPECT_EQ(gpu.productId, 0x7093u) << "the product is GPU_ID's top half";
    EXPECT_EQ(gpu.coreMask, 0x0000010000000003ull);
    EXPECT_EQ(gpu.l2Slices, 2);
    EXPECT_EQ(gpu.busBytes, 8u) << "a 64-bit bus moves 8 bytes a beat";
}

// A GPU with no id or no shader core is a driver this does not understand,
// and the counters it would give could not be laid out.
TEST(MaliProperties, WithoutAnIdOrAShaderCoreTheyAreRefused)
{
    std::vector<uint8_t> idOnly;
    Put(idOnly, kGpuId, U32, 0x70930010);
    MaliGpu gpu;
    EXPECT_FALSE(ReadMaliProperties(idOnly.data(), idOnly.size(), gpu));

    std::vector<uint8_t> coresOnly;
    Put(coresOnly, kShaderPresent, U64, 0x1);
    MaliGpu other;
    EXPECT_FALSE(ReadMaliProperties(coresOnly.data(), coresOnly.size(), other));
}

// A pair the driver's buffer ends in the middle of is not read: its value
// would come from past the end. The bytes past the end here hold a slice
// count, which must not be taken.
TEST(MaliProperties, APairCutOffAtTheEndIsNotRead)
{
    std::vector<uint8_t> bytes;
    Put(bytes, kGpuId, U32, 0x70930010);
    Put(bytes, kShaderPresent, U64, 0x1);
    const size_t given = bytes.size() + 4 + 2;  // the slice count's key and two of its eight bytes
    Put(bytes, kL2Slices, U64, 9);

    MaliGpu gpu;
    ASSERT_TRUE(ReadMaliProperties(bytes.data(), given, gpu));
    EXPECT_EQ(gpu.l2Slices, 1) << "the slice count was read from past what the driver gave";
}

// A dump is the front end, the tiler, each L2 slice, then a block for every
// bit of the core mask, whether that core is there or not. A sparse mask is
// the case to get right: counting cores in order instead of by their bit
// reads an absent core's block and leaves out a real one.
TEST(MaliDump, EachBlockCountsAsItsKindAndCoresSitAtTheirBit)
{
    MaliGpu gpu;
    gpu.l2Slices = 2;
    gpu.coreMask = 0b101;  // cores 0 and 2; no core 1
    constexpr int kSlot = 20;
    std::vector<uint32_t> dump = Dump(2 + 2 + 3);
    Counter(dump, 0, kSlot) = 1;      // front end
    Counter(dump, 1, kSlot) = 2;      // tiler
    Counter(dump, 2, kSlot) = 3;      // L2 slice 0
    Counter(dump, 3, kSlot) = 4;      // L2 slice 1
    Counter(dump, 4, kSlot) = 100;    // core 0
    Counter(dump, 5, kSlot) = 1000;   // core 1, not there
    Counter(dump, 6, kSlot) = 10000;  // core 2

    MaliSample sample;
    AddMaliDump(Bytes(dump), dump.size() * 4, gpu, sample);
    EXPECT_EQ(sample.At(MaliBlock::FrontEnd, kSlot), 1u);
    EXPECT_EQ(sample.At(MaliBlock::Tiler, kSlot), 2u);
    EXPECT_EQ(sample.At(MaliBlock::Memory, kSlot), 3u + 4u) << "every L2 slice adds up";
    EXPECT_EQ(sample.At(MaliBlock::Core, kSlot), 100u + 10000u) << "cores 0 and 2, and not the absent core 1";
}

// The first four words of a block are its header, not counts; counted,
// they would show up as work in slots 0 to 3.
TEST(MaliDump, ABlocksHeaderIsNotCounted)
{
    MaliGpu gpu;
    gpu.coreMask = 0b1;
    std::vector<uint32_t> dump = Dump(2 + 1 + 1);
    for (int slot = 0; slot < MaliSample::kSlots; ++slot)
    {
        Counter(dump, 0, slot) = 7;
    }

    MaliSample sample;
    AddMaliDump(Bytes(dump), dump.size() * 4, gpu, sample);
    for (int slot = 0; slot < 4; ++slot)
    {
        EXPECT_EQ(sample.At(MaliBlock::FrontEnd, slot), 0u) << "slot " << slot;
    }
    EXPECT_EQ(sample.At(MaliBlock::FrontEnd, 4), 7u);
}

// A core whose block would lie past the end of the driver's buffer is left
// out rather than read from whatever memory follows. The words past the end
// here are a block that must not be counted.
TEST(MaliDump, ACoreBlockPastTheEndOfTheBufferIsLeftOut)
{
    MaliGpu gpu;
    gpu.coreMask = 0b1001;  // cores 0 and 3
    std::vector<uint32_t> dump = Dump(2 + 1 + 4);
    Counter(dump, 3, 10) = 7;    // core 0
    Counter(dump, 6, 10) = 500;  // core 3, past what the buffer holds
    const size_t given = (2 + 1 + 1) * kBlockWords * 4;

    MaliSample sample;
    AddMaliDump(Bytes(dump), given, gpu, sample);
    EXPECT_EQ(sample.At(MaliBlock::Core, 10), 7u);
}
