#define NIBBLER_TEST_SUITE "TestPcCheck"
#include "NibblerTest.h"
#include "TempDir.h"

#include "core/MainThread.h"
#include "core/Object.h"
#include "core/utils/Paths.h"
#include "server/PcCheck.h"
#include "server/ServerMemory.h"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::TempDir;
using Status = PcCheckItem::Status;

namespace {

constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
constexpr double kMiB = 1024.0 * 1024.0;

#ifdef _WIN32
// nvidia-smi's answer on the laptop this is made for: the GPU, and its NPU
// without a compute capability or memory of its own.
const char* kN1xOutput =
    "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), 12.1, 621.47, 65536\r\n"
    "NVIDIA NPU, [N/A], 621.47, [N/A]\r\n";

// A PC that passes every check, as the laptop with 128 GB and a 64 GB
// share of it for the GPU.
PcFacts passingFacts()
{
    PcFacts facts;
    facts.architecture = "ARM64";
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi(kN1xOutput);
    facts.installedMemoryBytes = 128 * kGiB;
    facts.gpuShareBytes = 64 * kGiB - 3 * kMiB;
    facts.gpuShareSource = "DXGI";
    // What the share leaves Windows, and the part the GPU can map.
    facts.windowsMemoryBytes = 62.48 * kGiB;
    facts.windowsFreeBytes = 50 * kGiB;
    facts.sharedGpuMemoryBytes = 46.48 * kGiB;
    facts.freeDiskBytes = 300 * kGiB;
    facts.diskName = "C:\\";
    return facts;
}
#else
// nvidia-smi's answer on the laptop this is made for, as on Windows; the
// DGX Spark's rows have the same form, without a memory size.
const char* kN1xOutput =
    "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), 12.1, 621.47, 65536\r\n"
    "NVIDIA NPU, [N/A], 621.47, [N/A]\r\n";
const char* kSparkOutput = "NVIDIA GB10, 12.1, 580.95.05, [N/A]\n";

// A DGX Spark that passes every check: its 128 GB less what the firmware
// keeps, most of it free, a driver that knows the server's CUDA.
PcFacts passingFacts()
{
    PcFacts facts;
    facts.architecture = "aarch64";
    facts.nvidiaSmiFound = true;
    facts.gpus = PcCheck::parseNvidiaSmi(kSparkOutput);
    facts.cudaSupported = "13.0";
    facts.cudaNeeded = "13.0";
    facts.libcudaFound = 1;
    facts.glibcVersion = "2.39";
    facts.glibcNeeded = "2.39";
    facts.installedMemoryBytes = 119.7 * kGiB;
    facts.windowsMemoryBytes = 119.7 * kGiB;
    facts.windowsFreeBytes = 110 * kGiB;
    facts.freeDiskBytes = 3000 * kGiB;
    facts.diskName = "/";
    return facts;
}
#endif

const PcCheckItem* find(const std::vector<PcCheckItem>& items, const std::string& id)
{
    for (const PcCheckItem& item : items)
        if (item.id == id)
            return &item;
    return nullptr;
}

std::vector<std::string> idsOf(const std::vector<PcCheckItem>& items)
{
    std::vector<std::string> ids;
    for (const PcCheckItem& item : items)
        ids.push_back(item.id);
    return ids;
}

// Only `id` fails, and it says what to do.
void checkOnlyFailure(const char* row, const PcFacts& facts, const std::string& id,
                      const std::string& inValue, const std::string& inFix)
{
    NIBBLER_DATA_ROW(row);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(!PcCheck::allPassed(items));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(std::string(row) + ": " + item.id);
        if (item.id == id) {
            NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Failed));
            NIBBLER_VERIFY(item.value.find(inValue) != std::string::npos);
            NIBBLER_VERIFY(item.fix.find(inFix) != std::string::npos);
        } else {
            NIBBLER_VERIFY(item.status != Status::Failed);
        }
    }
}

void checkVersion(const char* have, const char* need, bool expected)
{
    NIBBLER_DATA_ROW(std::string(have) + " >= " + need);
    NIBBLER_COMPARE(PcCheck::versionAtLeast(have, need), expected);
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

// ---------------------------------------------------------------------
// parseNvidiaSmi()
// ---------------------------------------------------------------------

// The N1X's GPU row is read; its NPU row, without a compute capability,
// is no GPU.
NIBBLER_TEST_CASE(parsesTheN1xOutput)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(kN1xOutput);
    NIBBLER_COMPARE(rows.size(), size_t(1));
    NIBBLER_COMPARE(rows[0].name, std::string("NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU)"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[0].driver, std::string("621.47"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 65536.0);
}

// A name with a comma in it stays whole; Unix line ends, blank lines, a
// GPU whose memory is [N/A] and lines that are no rows are all taken in
// their stride.
NIBBLER_TEST_CASE(parsesOtherShapes)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(
        "\nGPU, with comma, 8.9, 560.10, 24564\n"
        "NVIDIA Something, 12.1, 616.41, [N/A]\n"
        "NVIDIA-SMI has failed because it couldn't communicate with the NVIDIA driver.\n"
        "  \n");
    NIBBLER_COMPARE(rows.size(), size_t(2));
    NIBBLER_COMPARE(rows[0].name, std::string("GPU, with comma"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("8.9"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 24564.0);
    NIBBLER_COMPARE(rows[1].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[1].memoryMiB, 0.0);

    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("").empty());
    NIBBLER_VERIFY(PcCheck::parseNvidiaSmi("No devices were found\r\n").empty());
}

// ---------------------------------------------------------------------
// versionAtLeast()
// ---------------------------------------------------------------------

NIBBLER_TEST_CASE(comparesVersions)
{
    checkVersion("621.47", "616.41", true);
    checkVersion("616.41", "616.41", true);
    checkVersion("616.40", "616.41", false);
    checkVersion("616.5", "616.41", false);
    checkVersion("700", "616.41", true);
    checkVersion("14.52.37029", "14.44", true);
    checkVersion("14.44", "14.44.0", true);
    checkVersion("14.40.33810", "14.44", false);
    checkVersion("", "616.41", false);
    checkVersion("[N/A]", "616.41", false);
    checkVersion("616.41 beta", "616.41", false);
    checkVersion(" 621.47 ", "616.41", true);
}

// ---------------------------------------------------------------------
// evaluate()
// ---------------------------------------------------------------------

#ifdef _WIN32
// The laptop as it should be: every check passes, in the server
// installer's order, and none needs fixing.
NIBBLER_TEST_CASE(aGoodPcPasses)
{
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts());
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "memory",
                                                              "gpuShare", "windowsMemory", "disk" }));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(item.fix, std::string());
        NIBBLER_VERIFY(!item.name.empty());
        NIBBLER_VERIFY(!item.value.empty());
    }
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    NIBBLER_COMPARE(find(items, "arm64")->name, std::string("Windows on Arm"));
    NIBBLER_COMPARE(find(items, "gpu")->name, std::string("NVIDIA GPU"));
    NIBBLER_COMPARE(find(items, "gpu")->value,
                    std::string("NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), compute capability 12.1"));
    NIBBLER_COMPARE(find(items, "driver")->value, std::string("621.47 (needs 616.41 or newer)"));
    NIBBLER_COMPARE(find(items, "memory")->value, std::string("128.0 GB installed"));
    NIBBLER_COMPARE(find(items, "gpuShare")->value, std::string("64.0 GB (needs 32 GB; from DXGI)"));
    NIBBLER_COMPARE(find(items, "windowsMemory")->name, std::string("Memory for Windows"));
    NIBBLER_VERIFY(find(items, "windowsMemory")->value.find("62.5 GB for Windows, 50.0 GB free")
                   != std::string::npos);
    NIBBLER_COMPARE(find(items, "disk")->value,
                    std::string("300.0 GB free on C:\\ (needs 50.0 GB)"));
}

NIBBLER_TEST_CASE(eachCheckFails)
{
    PcFacts facts = passingFacts();
    facts.architecture = "x64";
    checkOnlyFailure("x64", facts, "arm64", "x64", "Windows 11 on Arm");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4090, 8.9, 621.47, 24564\r\n");
    // The driver cannot be told without the GPU: unknown, not failed.
    checkOnlyFailure("another GPU", facts, "gpu", "NVIDIA GeForce RTX 4090 (8.9)", "compute capability 12.1");
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Unknown));

    facts = passingFacts();
    facts.gpus.clear();
    checkOnlyFailure("no GPU listed", facts, "gpu", "lists no GPU", "N1X");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, 610.10, 65536\r\n");
    checkOnlyFailure("old driver", facts, "driver", "610.10 (needs 616.41 or newer)", "Update the NVIDIA driver to 616.41");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, [N/A], 65536\r\n");
    checkOnlyFailure("unreadable driver", facts, "driver", "[N/A]", "616.41");

    // This fork removed the memory-size check: little memory is reported,
    // but it fails nothing.
    facts = passingFacts();
    facts.installedMemoryBytes = 32 * kGiB;
    {
        NIBBLER_DATA_ROW("32 GB");
        const std::vector<PcCheckItem> less = PcCheck::evaluate(facts);
        NIBBLER_COMPARE(static_cast<int>(find(less, "memory")->status), static_cast<int>(Status::Ok));
        NIBBLER_VERIFY(find(less, "memory")->value.find("32.0 GB installed") != std::string::npos);
        NIBBLER_VERIFY(PcCheck::allPassed(less));
    }

    facts = passingFacts();
    facts.gpuShareBytes = 16 * kGiB;
    checkOnlyFailure("16 GB share", facts, "gpuShare", "16.0 GB (needs 32 GB; from DXGI)",
                     "NVIDIA app > System > Advanced > GPU memory");

    facts = passingFacts();
    facts.freeDiskBytes = 20 * kGiB;
    checkOnlyFailure("full disk", facts, "disk", "20.0 GB free on C:\\", "Free 30.0 GB on C:\\");

    facts = passingFacts();
    facts.vcRuntimeNeeded = "14.44";
    checkOnlyFailure("no runtime", facts, "vcRuntime", "not installed (needs 14.44 or newer)",
                     "https://aka.ms/vc14/vc_redist.arm64.exe");

    facts.vcRuntimeInstalled = "14.40.33810";
    checkOnlyFailure("old runtime", facts, "vcRuntime", "14.40.33810 (needs 14.44 or newer)",
                     "Visual C++ Redistributable");
}

// Without nvidia-smi the GPU fails, and the fix is the driver, which
// brings it.
NIBBLER_TEST_CASE(withoutNvidiaSmi)
{
    PcFacts facts = passingFacts();
    facts.nvidiaSmiFound = false;
    facts.gpus.clear();
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* gpu = find(items, "gpu");
    NIBBLER_COMPARE(static_cast<int>(gpu->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(gpu->value, std::string("nvidia-smi not found"));
    NIBBLER_VERIFY(gpu->fix.find("Install the NVIDIA graphics driver 616.41 or newer") != std::string::npos);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Unknown));
    // The share DXGI reports still counts.
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpuShare")->status), static_cast<int>(Status::Ok));
}

// DXGI reports a few megabytes less than the share that was set; up to
// 256 MB short still passes, more does not.
NIBBLER_TEST_CASE(gpuShareAllowsDxgisShortfall)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 32 * kGiB - 200 * kMiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "gpuShare")->status),
                    static_cast<int>(Status::Ok));
    facts.gpuShareBytes = 32 * kGiB - 300 * kMiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "gpuShare")->status),
                    static_cast<int>(Status::Failed));
}

// Without DXGI's figure, nvidia-smi's memory of the GPU is the share; with
// neither, it fails.
NIBBLER_TEST_CASE(gpuShareFromNvidiaSmi)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 0;
    facts.gpuShareSource.clear();
    const PcCheckItem* share = nullptr;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    share = find(items, "gpuShare");
    NIBBLER_COMPARE(static_cast<int>(share->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(share->value, std::string("64.0 GB (needs 32 GB; from nvidia-smi)"));

    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA RTX Spark N1X, 12.1, 621.47, [N/A]\r\n");
    const std::vector<PcCheckItem> none = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(none, "gpuShare")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(none, "gpuShare")->value.find("from nowhere") != std::string::npos);
}

// Too large a share for the memory installed: the share passes its own
// check, and the memory for Windows warns, with the NVIDIA app's setting
// and its numbers -- the 128 GB laptop with a 96 GB share whose server
// found 17.5 of 30.5 GB free. A warning lets the setup go on.
NIBBLER_TEST_CASE(tooLargeAShareWarns)
{
    PcFacts facts = passingFacts();
    facts.gpuShareBytes = 95.99 * kGiB;
    facts.windowsMemoryBytes = 30.5 * kGiB;
    facts.windowsFreeBytes = 17.5 * kGiB;
    facts.sharedGpuMemoryBytes = 15.25 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "gpuShare")->status), static_cast<int>(Status::Ok));
    const PcCheckItem* windows = find(items, "windowsMemory");
    NIBBLER_COMPARE(static_cast<int>(windows->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(windows->value.find("30.5 GB for Windows, 17.5 GB free") != std::string::npos);
    NIBBLER_VERIFY(windows->fix.find("at most 80 GB") != std::string::npos);
    NIBBLER_VERIFY(windows->fix.find("NVIDIA app > System > Advanced > GPU memory") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    // Lowered to 79.99 GB: Windows 46.5 GB, and nothing to say.
    facts.gpuShareBytes = 79.99 * kGiB;
    facts.windowsMemoryBytes = 46.5 * kGiB;
    facts.windowsFreeBytes = 38 * kGiB;
    facts.sharedGpuMemoryBytes = 23.25 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "windowsMemory")->status),
                    static_cast<int>(Status::Ok));

    // Windows' figures unknown: unknown, no fix.
    facts.windowsMemoryBytes = 0;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "windowsMemory")->status),
                    static_cast<int>(Status::Unknown));

    // Too small a share: that row says what to do, and the memory for
    // Windows is not checked besides. The memory size is no longer judged
    // (this fork removed the memory-size check), so little memory does not
    // skip the row.
    PcFacts small = passingFacts();
    small.gpuShareBytes = 16 * kGiB;
    const std::vector<PcCheckItem> smallShare = PcCheck::evaluate(small);
    NIBBLER_VERIFY(find(smallShare, "windowsMemory") == nullptr);
    PcFacts littleMemory = passingFacts();
    littleMemory.installedMemoryBytes = 32 * kGiB;
    const std::vector<PcCheckItem> lessMemory = PcCheck::evaluate(littleMemory);
    NIBBLER_VERIFY(find(lessMemory, "windowsMemory") != nullptr);
    NIBBLER_VERIFY(PcCheck::allPassed(lessMemory));
}

// The model files already there need no space of their own any more.
NIBBLER_TEST_CASE(diskCountsTheModelFilesThere)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = 10 * kGiB;
    facts.modelBytesPresent = static_cast<int64_t>(45 * kGiB);
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* disk = find(items, "disk");
    NIBBLER_COMPARE(static_cast<int>(disk->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(disk->value,
                    std::string("10.0 GB free on C:\\ (needs 5.0 GB; 45.0 GB of model files already there)"));

    // All of them there: nothing more is needed.
    facts.freeDiskBytes = 0;
    facts.modelBytesPresent = static_cast<int64_t>(60 * kGiB);
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "disk")->status),
                    static_cast<int>(Status::Ok));
}

// A PC with 64 GB. This fork removed the memory-size checks: the 64 GB
// experimental settings are no longer applied automatically, the pagefile
// row is gone, and the memory row reports the size without judging it.
NIBBLER_TEST_CASE(sixtyFourGbIsNoLongerAnExperiment)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 48 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 14.7 * kGiB;
    facts.windowsFreeBytes = 8 * kGiB;
    facts.sharedGpuMemoryBytes = 7.4 * kGiB;
    facts.commitLimitBytes = 78.7 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    // The memory row reports the size and warns nothing.
    const PcCheckItem* memory = find(items, "memory");
    NIBBLER_COMPARE(static_cast<int>(memory->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(memory->value, std::string("64.0 GB installed"));
    NIBBLER_COMPARE(memory->fix, std::string());
    // No pagefile row any more, and the experimental settings are not
    // detected: the memory row never warns for the range.
    NIBBLER_VERIFY(find(items, "pagefile") == nullptr);
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(items));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(PcCheck::evaluate(passingFacts())));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_VERIFY(item.status != Status::Failed);
    }
}

// This fork removed the memory-size checks, and with them the pagefile
// row: no PC is judged on its commit limit any more.
NIBBLER_TEST_CASE(noPagefileRowAnyMore)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 64 * kGiB;
    facts.gpuShareBytes = 48 * kGiB - 3 * kMiB;
    facts.windowsMemoryBytes = 14.7 * kGiB;
    facts.windowsFreeBytes = 8 * kGiB;
    facts.sharedGpuMemoryBytes = 7.4 * kGiB;

    // The reporter's first pagefile, Windows' own choice: no row, whatever
    // the limit.
    facts.commitLimitBytes = 60.7 * kGiB;
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts), "pagefile") == nullptr);

    for (const double gbLimit : { 0.0, 40.0, 60.7, 71.9, 72.0, 78.7, 110.0 }) {
        NIBBLER_DATA_ROW(std::to_string(gbLimit));
        facts.commitLimitBytes = gbLimit * kGiB;
        NIBBLER_VERIFY(find(PcCheck::evaluate(facts), "pagefile") == nullptr);
    }

    // A PC with 128 GB: likewise no row.
    PcFacts large = passingFacts();
    large.commitLimitBytes = 40 * kGiB;
    NIBBLER_VERIFY(find(PcCheck::evaluate(large), "pagefile") == nullptr);
}

// What could not be read is unknown, and does not block.
NIBBLER_TEST_CASE(unknownDoesNotBlock)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = -1;
    facts.installedMemoryBytes = 0;
    facts.architecture.clear();
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "disk")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "memory")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "arm64")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(find(items, "disk")->fix, std::string());
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// The runtime is checked only where the server needs one, and passes when
// the one installed is as new.
NIBBLER_TEST_CASE(vcRuntimeOnlyWhenNeeded)
{
    PcFacts facts = passingFacts();
    facts.vcRuntimeInstalled = "14.52.37029";
    NIBBLER_VERIFY(find(PcCheck::evaluate(facts), "vcRuntime") == nullptr);

    facts.vcRuntimeNeeded = "14.44";
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "memory",
                                                              "gpuShare", "windowsMemory", "vcRuntime",
                                                              "disk" }));
    NIBBLER_COMPARE(static_cast<int>(find(items, "vcRuntime")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(find(items, "vcRuntime")->value, std::string("14.52.37029 (needs 14.44 or newer)"));
}

// Other limits, as the server installer's options set them. The memory
// size is no longer a limit (this fork removed the memory-size checks).
NIBBLER_TEST_CASE(limitsCanBeChanged)
{
    PcCheckLimits limits;
    limits.minDriver = "630.00";
    limits.computeCap = "12.1";
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts(), limits);
    // The memory row reports the size and fails nothing, whatever the
    // machine has.
    NIBBLER_COMPARE(static_cast<int>(find(items, "memory")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Failed));

    limits = PcCheckLimits();
    limits.minShareGB = 0.5;
    limits.minDiskGB = 0.5;
    const std::vector<PcCheckItem> small = PcCheck::evaluate(passingFacts(), limits);
    NIBBLER_VERIFY(find(small, "gpuShare")->value.find("needs 0.5 GB") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(small));
}

// ---------------------------------------------------------------------
// This PC
// ---------------------------------------------------------------------

// What this PC is, read for real. The tests build and run only on Windows
// on Arm; the rest depends on the machine, and is printed.
NIBBLER_TEST_CASE(gathersThisPc)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    // A folder that is not there yet: its volume is read all the same.
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target, 1234, "14.44");
    NIBBLER_COMPARE(facts.architecture, std::string("ARM64"));
    NIBBLER_VERIFY(facts.installedMemoryBytes > 0);
    NIBBLER_VERIFY(facts.freeDiskBytes >= 0);
    NIBBLER_VERIFY(!facts.diskName.empty());
    NIBBLER_COMPARE(facts.modelBytesPresent, int64_t(1234));
    NIBBLER_COMPARE(facts.vcRuntimeNeeded, std::string("14.44"));

    std::cout << "   this PC: " << facts.architecture << ", nvidia-smi "
              << (facts.nvidiaSmiFound ? "found" : "not found") << '\n';
    for (const GpuRow& gpu : facts.gpus)
        std::cout << "   GPU: " << gpu.name << ", " << gpu.computeCap << ", driver " << gpu.driver
                  << ", " << gpu.memoryMiB << " MiB\n";
    NIBBLER_VERIFY(facts.windowsMemoryBytes > 0);
    NIBBLER_VERIFY(facts.windowsFreeBytes > 0);
    std::cout << "   memory " << facts.installedMemoryBytes / kGiB << " GB, GPU share "
              << facts.gpuShareBytes / kGiB << " GB from " << facts.gpuShareSource << ", Windows "
              << facts.windowsMemoryBytes / kGiB << " GB (" << facts.windowsFreeBytes / kGiB
              << " free, the GPU maps " << facts.sharedGpuMemoryBytes / kGiB << "), "
              << facts.freeDiskBytes / kGiB << " GB free on " << facts.diskName
              << ", Visual C++ runtime '" << facts.vcRuntimeInstalled << "'\n";
    for (const PcCheckItem& item : PcCheck::evaluate(facts))
        std::cout << "   [" << (item.status == Status::Ok       ? "ok"
                                : item.status == Status::Failed ? "FAIL"
                                : item.status == Status::Warning ? "WARN"
                                                                 : "?")
                  << "] " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix)
                  << '\n';
}

// The check on a worker; the items on the main thread.
NIBBLER_TEST_CASE(runsAsync)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    Object context;
    std::vector<PcCheckItem> received;
    bool called = false;
    bool onMainThread = false;
    PcCheck::runAsync(&context, target, 0, [&](std::vector<PcCheckItem> items) {
        called = true;
        onMainThread = MainThread::isMainThread();
        received = std::move(items);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!called && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(called);
    NIBBLER_VERIFY(onMainThread);
    NIBBLER_COMPARE(find(received, "arm64")->value, std::string("ARM64"));
}

#else
// ---------------------------------------------------------------------
// parseCudaVersion()
// ---------------------------------------------------------------------

// The banner's CUDA version, as drivers before and after 580 write it.
NIBBLER_TEST_CASE(parsesTheCudaVersion)
{
    NIBBLER_COMPARE(PcCheck::parseCudaVersion(
                        "| NVIDIA-SMI 580.95.05    Driver Version: 580.95.05      CUDA Version: 13.0     |\n"),
                    std::string("13.0"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("| NVIDIA-SMI 595.01   Driver Version: 595.01   CUDA UMD Version: 13.5 |"),
                    std::string("13.5"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("CUDA Version:13.1."), std::string("13.1"));
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("CUDA Version: N/A"), std::string());
    NIBBLER_COMPARE(PcCheck::parseCudaVersion("No devices were found"), std::string());
    NIBBLER_COMPARE(PcCheck::parseCudaVersion(""), std::string());
}

// /proc/meminfo: MemTotal is the memory, MemAvailable what is free, in kB;
// other lines and broken ones are passed over.
NIBBLER_TEST_CASE(readsMeminfo)
{
    const MemoryFacts facts = ServerMemory::fromMeminfo("MemTotal:       125516096 kB\n"
                                                        "MemFree:         3106112 kB\n"
                                                        "MemAvailable:   115343360 kB\n"
                                                        "Buffers:           12345 kB\n"
                                                        "Broken line\n"
                                                        "SwapTotal:             0 kB\n");
    NIBBLER_COMPARE(facts.installedBytes, 125516096.0 * 1024);
    NIBBLER_COMPARE(facts.windowsBytes, 125516096.0 * 1024);
    NIBBLER_COMPARE(facts.windowsFreeBytes, 115343360.0 * 1024);
    NIBBLER_COMPARE(facts.gpuShareBytes, 0.0);
    NIBBLER_COMPARE(facts.sharedGpuBytes, 0.0);

    const MemoryFacts none = ServerMemory::fromMeminfo("");
    NIBBLER_COMPARE(none.installedBytes, 0.0);
    NIBBLER_COMPARE(none.windowsFreeBytes, 0.0);

    // This machine's, read for real.
    const MemoryFacts here = ServerMemory::read();
    NIBBLER_VERIFY(here.installedBytes > 0);
    NIBBLER_VERIFY(here.windowsFreeBytes > 0);
    NIBBLER_VERIFY(here.windowsFreeBytes <= here.installedBytes);
}

// The DGX Spark's row: no memory size, which is the system's.
NIBBLER_TEST_CASE(parsesTheSparkOutput)
{
    const std::vector<GpuRow> rows = PcCheck::parseNvidiaSmi(kSparkOutput);
    NIBBLER_COMPARE(rows.size(), size_t(1));
    NIBBLER_COMPARE(rows[0].name, std::string("NVIDIA GB10"));
    NIBBLER_COMPARE(rows[0].computeCap, std::string("12.1"));
    NIBBLER_COMPARE(rows[0].driver, std::string("580.95.05"));
    NIBBLER_COMPARE(rows[0].memoryMiB, 0.0);
}

// ---------------------------------------------------------------------
// evaluate() on Linux
// ---------------------------------------------------------------------

// The DGX Spark as it should be: every check passes, in install.sh's
// order, and none needs fixing.
NIBBLER_TEST_CASE(aGoodSparkPasses)
{
    const std::vector<PcCheckItem> items = PcCheck::evaluate(passingFacts());
    NIBBLER_COMPARE(idsOf(items), (std::vector<std::string>{ "arm64", "gpu", "driver", "glibc", "memory",
                                                              "memoryFree", "disk" }));
    for (const PcCheckItem& item : items) {
        NIBBLER_DATA_ROW(item.id);
        NIBBLER_COMPARE(static_cast<int>(item.status), static_cast<int>(Status::Ok));
        NIBBLER_COMPARE(item.fix, std::string());
        NIBBLER_VERIFY(!item.name.empty());
        NIBBLER_VERIFY(!item.value.empty());
    }
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    NIBBLER_COMPARE(find(items, "arm64")->name, std::string("Arm Linux"));
    NIBBLER_COMPARE(find(items, "arm64")->value, std::string("aarch64"));
    NIBBLER_COMPARE(find(items, "gpu")->value, std::string("NVIDIA GB10, compute capability 12.1"));
    NIBBLER_COMPARE(find(items, "driver")->value,
                    std::string("580.95.05, CUDA 13.0 (the server is built with CUDA 13.0)"));
    NIBBLER_COMPARE(find(items, "glibc")->value, std::string("glibc 2.39 (needs 2.39 or newer)"));
    NIBBLER_COMPARE(find(items, "memory")->value,
                    std::string("119.7 GB; Linux and the GPU share it: there is no GPU memory share to set"));
    NIBBLER_COMPARE(find(items, "memoryFree")->name, std::string("Memory free now"));
    NIBBLER_VERIFY(find(items, "memoryFree")->value.find("110.0 GB available of 119.7 GB") != std::string::npos);
    NIBBLER_COMPARE(find(items, "disk")->value, std::string("3000.0 GB free on / (needs 50.0 GB)"));
}

NIBBLER_TEST_CASE(eachLinuxCheckFails)
{
    PcFacts facts = passingFacts();
    facts.architecture = "x86_64";
    checkOnlyFailure("x86_64", facts, "arm64", "x86_64", "DGX Spark");

    facts = passingFacts();
    facts.gpus = PcCheck::parseNvidiaSmi("NVIDIA GeForce RTX 4090, 8.9, 580.95.05, 24564\n");
    checkOnlyFailure("another GPU", facts, "gpu", "NVIDIA GeForce RTX 4090 (8.9)", "compute capability 12.1");
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Unknown));

    facts = passingFacts();
    facts.nvidiaSmiFound = false;
    facts.gpus.clear();
    checkOnlyFailure("no nvidia-smi", facts, "gpu", "nvidia-smi not found", "sudo apt full-upgrade");

    // A driver for an older CUDA than the server's cannot run it.
    facts = passingFacts();
    facts.cudaSupported = "12.8";
    checkOnlyFailure("CUDA 12", facts, "driver",
                     "580.95.05, CUDA 12.8; the server is built with CUDA 13.0 and needs the NVIDIA driver 580 or "
                     "newer (CUDA 13.0)",
                     "Install an NVIDIA driver for CUDA 13.0 or newer (driver 580 or newer) and restart; DGX OS 7 "
                     "already ships driver 580.");

    facts = passingFacts();
    facts.libcudaFound = 0;
    checkOnlyFailure("no libcuda", facts, "cudaLibrary", "libcuda.so.1", "NVIDIA's driver packages");

    facts = passingFacts();
    facts.glibcVersion = "2.35";
    checkOnlyFailure("old glibc", facts, "glibc", "glibc 2.35 (needs 2.39 or newer)", "Ubuntu 24.04");

    // This fork removed the memory-size check: little memory is reported,
    // but it fails nothing, and what is free is judged besides.
    facts = passingFacts();
    facts.installedMemoryBytes = 30 * kGiB;
    facts.windowsMemoryBytes = 30 * kGiB;
    facts.windowsFreeBytes = 25 * kGiB;
    {
        NIBBLER_DATA_ROW("32 GB");
        const std::vector<PcCheckItem> less = PcCheck::evaluate(facts);
        NIBBLER_COMPARE(static_cast<int>(find(less, "memory")->status), static_cast<int>(Status::Ok));
        NIBBLER_VERIFY(find(less, "memory")->value.find("30.0 GB") != std::string::npos);
        NIBBLER_VERIFY(find(less, "memoryFree") != nullptr);
        NIBBLER_VERIFY(PcCheck::allPassed(less));
    }

    facts = passingFacts();
    facts.freeDiskBytes = 20 * kGiB;
    checkOnlyFailure("full disk", facts, "disk", "20.0 GB free on /", "Free 30.0 GB on /");
}

// The driver by the CUDA version the server was built with, as the
// server's install.sh judges it: an older one fails (the server refuses to
// start on it), one that says none warns. Before a server is installed the
// needed CUDA is 13.0, which DGX OS 7's stock driver 580 runs.
NIBBLER_TEST_CASE(theDriverFollowsTheServersCuda)
{
    // DGX OS 7 as it ships: driver 580, CUDA 13.0, before and after the
    // server is installed.
    PcFacts facts = passingFacts();
    facts.cudaNeeded.clear();
    // In a local: a member reached through the temporary list would dangle.
    const std::vector<PcCheckItem> stock = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(stock, "driver")->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(find(stock, "driver")->value,
                    std::string("580.95.05, CUDA 13.0 (the server is built with CUDA 13.0)"));
    // A newer driver than needed passes.
    facts.cudaSupported = "13.5";
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "driver")->status),
                    static_cast<int>(Status::Ok));
    // An older minor version fails now, as the server will not start.
    facts.cudaSupported = "12.9";
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(find(items, "driver")->fix.find("DGX OS 7 already ships driver 580") != std::string::npos);

    // A package built with CUDA 13.5 on driver 580: fails, with R620 named.
    facts = passingFacts();
    facts.cudaNeeded = "13.5";
    items = PcCheck::evaluate(facts);
    const PcCheckItem* driver = find(items, "driver");
    NIBBLER_COMPARE(static_cast<int>(driver->status), static_cast<int>(Status::Failed));
    NIBBLER_COMPARE(driver->value, std::string("580.95.05, CUDA 13.0; the server is built with CUDA 13.5 and needs "
                                               "the NVIDIA driver R620 or newer (CUDA 13.5)"));
    NIBBLER_VERIFY(driver->fix.find("nvidia-driver-620-open") != std::string::npos);
    NIBBLER_VERIFY(!PcCheck::allPassed(items));

    // Another version the package names: said in its own words.
    facts.cudaNeeded = "13.2";
    items = PcCheck::evaluate(facts);
    driver = find(items, "driver");
    NIBBLER_COMPARE(static_cast<int>(driver->status), static_cast<int>(Status::Failed));
    NIBBLER_VERIFY(driver->value.find("needs the NVIDIA driver for CUDA 13.2 or newer") != std::string::npos);
    NIBBLER_VERIFY(driver->fix.find("Install an NVIDIA driver for CUDA 13.2 or newer") != std::string::npos);

    // nvidia-smi without a CUDA version: a warning, which lets the setup go
    // on, with what to do if the server does not start.
    facts = passingFacts();
    facts.cudaSupported.clear();
    items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "driver")->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(find(items, "driver")->value.find("does not say which CUDA version") != std::string::npos);
    NIBBLER_VERIFY(find(items, "driver")->fix.find("If the server does not start: Install an NVIDIA driver for "
                                                    "CUDA 13.0")
                   != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// A machine with 64 GB. This fork removed the memory-size checks: the
// memory row reports the size without judging it, the experimental
// settings are no longer detected, and what is free is judged with the
// default settings.
NIBBLER_TEST_CASE(sixtyFourGbIsNoLongerAnExperiment)
{
    PcFacts facts = passingFacts();
    facts.installedMemoryBytes = 60 * kGiB;
    facts.windowsMemoryBytes = 60 * kGiB;
    facts.windowsFreeBytes = 50 * kGiB;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
    const PcCheckItem* memory = find(items, "memory");
    NIBBLER_COMPARE(static_cast<int>(memory->status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(memory->value.find("60.0 GB") != std::string::npos);
    NIBBLER_COMPARE(memory->fix, std::string());
    // The experimental settings are no longer detected.
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(items));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(PcCheck::evaluate(passingFacts())));
    // What is free is judged besides, with the default settings.
    const PcCheckItem* free = find(items, "memoryFree");
    NIBBLER_VERIFY(free != nullptr);
    std::cout << "   64 GB: " << free->value << '\n';
    facts.windowsFreeBytes = 40 * kGiB;
    const std::vector<PcCheckItem> busy = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(PcCheck::allPassed(busy) || find(busy, "memoryFree") != nullptr);
    // Below the old experimental band it is reported, not failed.
    facts.installedMemoryBytes = facts.windowsMemoryBytes = 50 * kGiB;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "memory")->status),
                    static_cast<int>(Status::Ok));
}

// The C library and libcuda are rows only where there is something to say:
// no glibc the server names, libcuda found or not known.
NIBBLER_TEST_CASE(optionalRowsOnlyWhenTheyCount)
{
    PcFacts facts = passingFacts();
    facts.glibcNeeded.clear();
    facts.libcudaFound = -1;
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_VERIFY(find(items, "glibc") == nullptr);
    NIBBLER_VERIFY(find(items, "cudaLibrary") == nullptr);
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// Under WSL the memory is Windows' gift to Linux, and its row says where the
// share is set.
NIBBLER_TEST_CASE(wslSaysWhereTheShareIs)
{
    PcFacts facts = passingFacts();
    facts.wsl = true;
    const PcCheckItem* memory = find(PcCheck::evaluate(facts), "memory");
    NIBBLER_VERIFY(memory->value.find("WSL: this is what Windows gives Linux") != std::string::npos);
}

// Too little free now warns; a running server, which holds that memory
// itself, is not judged; figures that could not be read are unknown.
NIBBLER_TEST_CASE(memoryFreeNow)
{
    PcFacts facts = passingFacts();
    facts.windowsFreeBytes = 20 * kGiB;
    std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    const PcCheckItem* free = find(items, "memoryFree");
    NIBBLER_COMPARE(static_cast<int>(free->status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(free->fix.find("other model servers above all") != std::string::npos);
    NIBBLER_VERIFY(PcCheck::allPassed(items));

    facts.serverPid = 4321;
    items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "memoryFree")->status), static_cast<int>(Status::Ok));
    NIBBLER_VERIFY(find(items, "memoryFree")->value.find("process 4321") != std::string::npos);

    facts = passingFacts();
    facts.windowsFreeBytes = 0;
    NIBBLER_COMPARE(static_cast<int>(find(PcCheck::evaluate(facts), "memoryFree")->status),
                    static_cast<int>(Status::Unknown));
}

NIBBLER_TEST_CASE(diskCountsTheModelFilesThere)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = 10 * kGiB;
    facts.modelBytesPresent = static_cast<int64_t>(45 * kGiB);
    const PcCheckItem* disk = find(PcCheck::evaluate(facts), "disk");
    NIBBLER_COMPARE(static_cast<int>(disk->status), static_cast<int>(Status::Ok));
    NIBBLER_COMPARE(disk->value, std::string("10.0 GB free on / (needs 5.0 GB; 45.0 GB of model files already there)"));
}

NIBBLER_TEST_CASE(unknownDoesNotBlock)
{
    PcFacts facts = passingFacts();
    facts.freeDiskBytes = -1;
    facts.installedMemoryBytes = 0;
    facts.architecture.clear();
    const std::vector<PcCheckItem> items = PcCheck::evaluate(facts);
    NIBBLER_COMPARE(static_cast<int>(find(items, "disk")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "memory")->status), static_cast<int>(Status::Unknown));
    NIBBLER_COMPARE(static_cast<int>(find(items, "arm64")->status), static_cast<int>(Status::Unknown));
    NIBBLER_VERIFY(PcCheck::allPassed(items));
}

// What this machine is, read for real; the rest depends on the machine, and
// is printed.
NIBBLER_TEST_CASE(gathersThisMachine)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())) + "/not/yet/there");
    const PcFacts facts = PcCheck::gather(target, 1234, {});
    NIBBLER_COMPARE(facts.architecture, std::string("aarch64"));
    NIBBLER_VERIFY(facts.installedMemoryBytes > 0);
    NIBBLER_VERIFY(facts.windowsFreeBytes > 0);
    NIBBLER_VERIFY(facts.freeDiskBytes >= 0);
    NIBBLER_VERIFY(!facts.diskName.empty() && facts.diskName.front() == '/');
    NIBBLER_VERIFY(!facts.glibcVersion.empty());
    NIBBLER_COMPARE(facts.modelBytesPresent, int64_t(1234));
    std::cout << "   this machine: " << facts.architecture << (facts.wsl ? " (WSL)" : "") << ", nvidia-smi "
              << (facts.nvidiaSmiFound ? "found" : "not found") << ", CUDA '" << facts.cudaSupported
              << "', libcuda " << facts.libcudaFound << ", glibc " << facts.glibcVersion << '\n';
    for (const GpuRow& gpu : facts.gpus)
        std::cout << "   GPU: " << gpu.name << ", " << gpu.computeCap << ", driver " << gpu.driver << '\n';
    for (const PcCheckItem& item : PcCheck::evaluate(facts))
        std::cout << "   [" << (item.status == Status::Ok       ? "ok"
                                : item.status == Status::Failed ? "FAIL"
                                : item.status == Status::Warning ? "WARN"
                                                                 : "?")
                  << "] " << item.name << ": " << item.value << (item.fix.empty() ? "" : " -- " + item.fix)
                  << '\n';
}

NIBBLER_TEST_CASE(runsAsync)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    Object context;
    std::vector<PcCheckItem> received;
    bool called = false;
    bool onMainThread = false;
    PcCheck::runAsync(&context, target, 0, [&](std::vector<PcCheckItem> items) {
        called = true;
        onMainThread = MainThread::isMainThread();
        received = std::move(items);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!called && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(called);
    NIBBLER_VERIFY(onMainThread);
    NIBBLER_VERIFY(find(received, "arm64") != nullptr);
    NIBBLER_COMPARE(find(received, "arm64")->value, std::string("aarch64"));
}
#endif

// A context gone before the result arrives hears nothing.
NIBBLER_TEST_CASE(runsAsyncNotForAContextGone)
{
    TempDir dir("nibbler-pccheck");
    NIBBLER_VERIFY(dir.isValid());
    const ServerLayout target(Paths::fromFsPath(std::filesystem::path(dir.path())));
    bool called = false;
    {
        auto context = std::make_unique<Object>();
        PcCheck::runAsync(context.get(), target, 0, [&called](std::vector<PcCheckItem>) { called = true; });
    }
    // A second check, started after the first and doing the same, marks
    // when the first will have posted too; a second more covers the two
    // finishing in the other order.
    Object witness;
    bool witnessed = false;
    PcCheck::runAsync(&witness, target, 0, [&witnessed](std::vector<PcCheckItem>) { witnessed = true; });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!witnessed && std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    NIBBLER_VERIFY(witnessed);
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < until) {
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    NIBBLER_VERIFY(!called);
}
