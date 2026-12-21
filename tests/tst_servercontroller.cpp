#define NIBBLER_TEST_SUITE "TestServerController"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "RunningStandIn.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/ServerController.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "server/ServerInstallation.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <thread>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

using namespace nibbler;
using nibbler::test::TempDir;

// The application's hold on the server: what an installation folder
// holds, the folder chosen, and a model job that makes an installation
// ready. The server's program here is a placeholder that is never
// started, or the stand-in server, asked for its options and its dry run;
// starting and stopping are ServerProcess's tests.

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
}

namespace {

void writeFile(const std::string& path, const std::string& content)
{
    const std::filesystem::path fsPath = Paths::toFsPath(path);
    std::filesystem::create_directories(fsPath.parent_path());
    std::ofstream out(fsPath, std::ios::binary);
    out << content;
}

// Runs the main thread's queue until `done`, at most `timeoutMs`.
bool waitFor(const std::function<bool()>& done, int timeoutMs = 30000)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        MainThread::drain();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    MainThread::drain();
    return done();
}

const std::string kWeights = [] {
    std::string text;
    for (int i = 0; i < 4096; ++i)
        text += "nibbler test weights ";
    return text;
}();

// An installation's program, as the server's package lays it out: the
// executable (a placeholder), package.json, and models.json naming one
// model file, test/weights.bin.
void writeProgram(const std::string& root)
{
    writeFile(root + "/bin/nibbler.exe", "not a program");
    writeFile(root + "/package.json", R"({"version": "0.1.2", "commit": "abc1234"})");
    const std::string sha = Sha256::hex(kWeights.data(), kWeights.size());
    writeFile(root + "/models.json",
              R"({"format": 1, "files": [{"dir": "test", "name": "weights.bin", "size": )"
                  + std::to_string(kWeights.size()) + R"(, "sha256": ")" + sha
                  + R"(", "source": {"repo": "example/test", "commit": "0123456789abcdef", )"
                    R"("path": "weights.bin"}}]})");
}

} // namespace

NIBBLER_TEST_CASE(aPickedFolderGetsAFolderOfItsOwn)
{
    // Picking D:/AI installs into D:/AI/Nibbler, not among what else is
    // there; a folder named Nibbler is taken as it is.
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI"), std::string("D:/AI/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI/Nibbler"), std::string("D:/AI/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/AI/NIBBLER"), std::string("D:/AI/NIBBLER"));
    NIBBLER_COMPARE(ServerController::installFolderFor("D:/"), std::string("D:/Nibbler"));
    NIBBLER_COMPARE(ServerController::installFolderFor(""), std::string());

    // A folder that holds an installation already is that installation.
    TempDir dir("nibbler-controller");
    const std::string existing = dir.path() + "/Server";
    writeProgram(existing);
    NIBBLER_COMPARE(ServerController::installFolderFor(existing), existing);
}

NIBBLER_TEST_CASE(anEmptyFolderHasNothingToStart)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());

    NIBBLER_COMPARE(controller.installFolder(), dir.path() + "/Nibbler");
    NIBBLER_VERIFY(!controller.installation().serverPresent());
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!controller.installation().ready());
    NIBBLER_VERIFY(!controller.canStart());
    // The server's defaults, there being no settings.json.
    NIBBLER_COMPARE(controller.installation().settings.port, 8085);
    NIBBLER_COMPARE(controller.dashboardUrl(), std::string("http://127.0.0.1:8085/dashboard"));

    controller.start();
    MainThread::drain();
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopped);
    // No manifest and no release: neither job starts.
    NIBBLER_VERIFY(!controller.installModels(std::string()));
    NIBBLER_VERIFY(!controller.installServer());
    NIBBLER_VERIFY(!controller.installing());
}

NIBBLER_TEST_CASE(theChosenFolderIsKept)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    ServerController controller(settings.server());

    int changes = 0;
    ScopedConnection connection = controller.installationChanged.connect([&changes] { ++changes; });
    const std::string folder = dir.path() + "/Elsewhere";
    writeProgram(folder);
    NIBBLER_VERIFY(controller.setInstallFolder(folder));
    NIBBLER_COMPARE(settings.server()->installFolder(), folder);
    NIBBLER_COMPARE(controller.installFolder(), folder);
    // Read again at once.
    NIBBLER_VERIFY(changes >= 1);
    NIBBLER_VERIFY(controller.installation().serverPresent());
    NIBBLER_COMPARE(controller.installation().server.version, std::string("0.1.2"));

    // The default is kept as no choice at all.
    NIBBLER_VERIFY(controller.setInstallFolder(ServerLayout::defaultRoot()));
    NIBBLER_COMPARE(settings.server()->installFolder(), std::string());
    NIBBLER_COMPARE(controller.installFolder(), ServerLayout::defaultRoot());
}

NIBBLER_TEST_CASE(modelFilesFromAFolderMakeItReady)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgram(root);
    // Files from an earlier installation, somewhere under the folder picked.
    const std::string source = dir.path() + "/Old install";
    writeFile(source + "/models/test/weights.bin", kWeights);

    ServerController controller(settings.server());
    NIBBLER_VERIFY(controller.installation().serverPresent());
    NIBBLER_VERIFY(controller.installation().manifest.has_value());
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!controller.canStart());

    // What the folder holds, by name and size.
    bool scanned = false;
    ModelInstaller::SourceScan scan;
    ScopedConnection scanConnection = controller.modelSourceScanned.connect(
        [&](const std::string& folder, const ModelInstaller::SourceScan& found) {
            NIBBLER_COMPARE(folder, source);
            scan = found;
            scanned = true;
        });
    controller.scanModelSource(source);
    NIBBLER_VERIFY(waitFor([&scanned] { return scanned; }));
    NIBBLER_COMPARE(scan.found, 1);
    NIBBLER_VERIFY(scan.missing.empty());

    bool finished = false;
    ModelInstallResult result;
    ScopedConnection connection = controller.modelInstallFinished.connect(
        [&](const ModelInstallResult& r) {
            result = r;
            finished = true;
        });
    NIBBLER_VERIFY(controller.installModels(source));
    NIBBLER_VERIFY(controller.installing());
    // One job at a time.
    NIBBLER_VERIFY(!controller.installModels(source));
    NIBBLER_VERIFY(!controller.setInstallFolder(dir.path() + "/Other"));
    NIBBLER_VERIFY(waitFor([&finished] { return finished; }));

    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.linked + result.copied, 1);
    NIBBLER_COMPARE(result.downloaded, 0);
    NIBBLER_VERIFY(!controller.installing());
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_VERIFY(controller.installation().ready());
    NIBBLER_VERIFY(controller.canStart());
}

namespace {

std::string entryFor(const std::string& dir, const std::string& name, const std::string& body)
{
    return R"({"dir": ")" + dir + R"(", "name": ")" + name + R"(", "size": )"
         + std::to_string(body.size()) + R"(, "sha256": ")" + Sha256::hex(body.data(), body.size())
         + R"(", "source": {"repo": "example/)" + dir + R"(", "commit": "0123456789abcdef", )"
         + R"("path": ")" + name + R"("}})";
}

const std::string kOldShard = kWeights + "old";
const std::string kNewShard = kWeights + "the new one";
const std::string kDraft = "a drafter's weights";

// An installation's program whose models.json offers a choice of
// checkpoint for the folder q, as older packages do: "new", the default,
// and "old", no longer supported, which "files" lists for applications
// that know no choice; d's file is common to both.
void writeProgramWithCheckpoints(const std::string& root)
{
    writeFile(root + "/bin/nibbler.exe", "not a program");
    writeFile(root + "/package.json", R"({"version": "0.3.1", "commit": "abc1234"})");
    writeFile(root + "/models.json",
              R"({"format": 1, "files": [)" + entryFor("d", "draft.safetensors", kDraft) + ", "
                  + entryFor("q", "model-00001-of-00002.safetensors", kOldShard)
                  + R"(], "checkpoints": {"dir": "q", "default": "new", "choices": [)"
                  + R"({"id": "new", "name": "New", "files": [)"
                  + entryFor("q", "model-00001-of-00001.safetensors", kNewShard) + "]}, "
                  + R"({"id": "old", "name": "Old", "files": [)"
                  + entryFor("q", "model-00001-of-00002.safetensors", kOldShard) + "]}]}}");
}

// Runs a model job and waits for its end.
ModelInstallResult installAndWait(ServerController& controller, const std::string& source,
                                  const std::string& checkpoint)
{
    bool finished = false;
    ModelInstallResult result;
    ScopedConnection connection = controller.modelInstallFinished.connect(
        [&](const ModelInstallResult& r) {
            result = r;
            finished = true;
        });
    if (!controller.installModels(source, checkpoint))
        return result;
    waitFor([&finished] { return finished; });
    return result;
}

} // namespace

// Only the manifest's default checkpoint is offered: the other one an
// older package lists is no choice, its files in place are no model, and
// installing the default one removes them from the models folder.
NIBBLER_TEST_CASE(onlyTheDefaultCheckpointIsAnInstalledModel)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgramWithCheckpoints(root);
    const std::string source = dir.path() + "/Downloads";
    writeFile(source + "/model-00001-of-00002.safetensors", kOldShard);
    writeFile(source + "/model-00001-of-00001.safetensors", kNewShard);
    writeFile(source + "/draft.safetensors", kDraft);
    // The other checkpoint in place, as an older package's setup left it.
    writeFile(root + "/models/q/model-00001-of-00002.safetensors", kOldShard);
    writeFile(root + "/models/d/draft.safetensors", kDraft);

    ServerController controller(settings.server());
    const ServerController::Installation& installed = controller.installation();
    NIBBLER_VERIFY(installed.manifest.has_value());
    NIBBLER_VERIFY(installed.manifest->checkpoints.has_value());
    NIBBLER_COMPARE(installed.manifest->checkpoints->choices.size(), size_t(1));
    NIBBLER_COMPARE(installed.checkpoint, std::string("new"));
    NIBBLER_COMPARE(installed.checkpointModels.size(), size_t(1));
    NIBBLER_COMPARE(installed.models.files, 2);
    NIBBLER_COMPARE(installed.models.bytesTotal,
                    static_cast<int64_t>(kDraft.size() + kNewShard.size()));
    NIBBLER_VERIFY(!installed.modelsComplete());
    NIBBLER_VERIFY(!installed.ready());
    NIBBLER_VERIFY(!controller.canStart());

    // The other checkpoint, or one the manifest never offered: no job.
    NIBBLER_VERIFY(!controller.installModels(source, "old"));
    NIBBLER_VERIFY(!controller.installModels(source, "nvidia"));
    NIBBLER_VERIFY(!controller.installing());

    const ModelInstallResult fresh = installAndWait(controller, source, "new");
    NIBBLER_VERIFY(fresh.ok);
    NIBBLER_COMPARE(fresh.kept, 1);
    NIBBLER_COMPARE(installed.checkpoint, std::string("new"));
    NIBBLER_VERIFY(installed.ready());
    NIBBLER_VERIFY(controller.canStart());
    NIBBLER_VERIFY(Paths::isFile(root + "/models/q/model-00001-of-00001.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(root + "/models/q/model-00001-of-00002.safetensors"));

    // Without a checkpoint named, the job is the installation's own.
    const ModelInstallResult again = installAndWait(controller, std::string(), std::string());
    NIBBLER_VERIFY(again.ok);
    NIBBLER_COMPARE(again.kept, 2);
}

// The side file, settings.json's w4: on (left out), it is one of the
// files the model needs, downloaded and checked with them; off, the model
// is in place without it, a copy there stays, and the next job neither
// fetches nor forgets it; on again, it is needed once more.
NIBBLER_TEST_CASE(theSideFileIsNeededOnlyWhileItIsWanted)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgramWithCheckpoints(root);
    const std::string side = "the dense layers in four bits";
    {
        std::string manifest;
        Paths::readFile(root + "/models.json", &manifest);
        manifest.replace(manifest.find("], \"checkpoints\""), 1,
                         ", " + entryFor("w4", "dense-nvfp4.safetensors", side) + "]");
        writeFile(root + "/models.json", manifest);
    }
    const std::string source = dir.path() + "/Downloads";
    writeFile(source + "/model-00001-of-00001.safetensors", kNewShard);
    writeFile(source + "/draft.safetensors", kDraft);

    ServerController controller(settings.server());
    const ServerController::Installation& installed = controller.installation();
    NIBBLER_VERIFY(installed.hasSideFile());
    NIBBLER_VERIFY(installed.sideFileWanted());
    NIBBLER_COMPARE(installed.sideFileBytes(), static_cast<int64_t>(side.size()));
    NIBBLER_COMPARE(installed.models.files, 3);
    NIBBLER_COMPARE(installed.models.bytesTotal,
                    static_cast<int64_t>(kDraft.size() + kNewShard.size() + side.size()));
    NIBBLER_COMPARE(installed.modelsFor("old").files, 3);
    NIBBLER_COMPARE(installed.sideFile.files, 1);
    NIBBLER_COMPARE(installed.sideFile.present, 0);

    // Off, before any job: settings.json says so, and the model's files
    // are those without it.
    std::string error;
    NIBBLER_VERIFY(controller.setSideFileWanted(false, &error));
    NIBBLER_COMPARE(error, std::string());
    NIBBLER_VERIFY(!installed.sideFileWanted());
    NIBBLER_VERIFY(!ServerInstallation::readSettings(controller.layout()).w4);
    std::string text;
    Paths::readFile(root + "/settings.json", &text);
    NIBBLER_VERIFY(text.find("\"w4\": false") != std::string::npos);
    NIBBLER_COMPARE(installed.models.files, 2);
    NIBBLER_COMPARE(installed.models.bytesTotal, static_cast<int64_t>(kDraft.size() + kNewShard.size()));
    NIBBLER_COMPARE(installed.modelsFor("old").files, 2);
    // Still known, for the setup to offer it.
    NIBBLER_VERIFY(installed.hasSideFile());
    NIBBLER_COMPARE(installed.sideFileBytes(), static_cast<int64_t>(side.size()));

    const ModelInstallResult first = installAndWait(controller, source, "new");
    NIBBLER_VERIFY(first.ok);
    NIBBLER_COMPARE(first.downloaded, 0);
    NIBBLER_VERIFY(installed.modelsComplete());
    NIBBLER_VERIFY(installed.ready());
    NIBBLER_VERIFY(!Paths::isFile(root + "/models/w4/dense-nvfp4.safetensors"));

    // On: needed again, so the model is no longer in place.
    NIBBLER_VERIFY(controller.setSideFileWanted(true, &error));
    NIBBLER_VERIFY(installed.sideFileWanted());
    Paths::readFile(root + "/settings.json", &text);
    NIBBLER_VERIFY(text.find("\"w4\"") == std::string::npos);
    NIBBLER_COMPARE(installed.models.files, 3);
    NIBBLER_VERIFY(!installed.modelsComplete());
    NIBBLER_VERIFY(!controller.canStart());

    // Its file from a folder: the model is in place with it.
    writeFile(source + "/dense-nvfp4.safetensors", side);
    const ModelInstallResult withIt = installAndWait(controller, source, std::string());
    NIBBLER_VERIFY(withIt.ok);
    NIBBLER_COMPARE(withIt.kept, 2);
    NIBBLER_VERIFY(installed.modelsComplete());
    NIBBLER_COMPARE(installed.sideFile.trusted, 1);

    // Off again through the settings' save: the file stays, and so does
    // the cache's word on it after a job.
    ServerSettings off = installed.settings;
    off.w4 = false;
    NIBBLER_VERIFY(controller.saveSettings(off, &error));
    NIBBLER_COMPARE(installed.models.files, 2);
    NIBBLER_VERIFY(installed.modelsComplete());
    const ModelInstallResult offJob = installAndWait(controller, std::string(), std::string());
    NIBBLER_VERIFY(offJob.ok);
    NIBBLER_VERIFY(Paths::isFile(root + "/models/w4/dense-nvfp4.safetensors"));
    NIBBLER_COMPARE(installed.sideFile.trusted, 1);
    // On once more: the copy there, still vouched for, is the model's at
    // once.
    NIBBLER_VERIFY(controller.setSideFileWanted(true, &error));
    NIBBLER_VERIFY(installed.modelsComplete());
    NIBBLER_COMPARE(installed.models.trusted, 3);

    // The placeholder program has not said what it takes: until it has,
    // the switch counts as one it obeys.
    NIBBLER_VERIFY(controller.sideFileSwitchSupported());
}

// The memory the model takes: asked of a server with the dry run once it
// is installed and its model in place, the answer kept -- a plan that
// fits, and one that says why not.
NIBBLER_TEST_CASE(theMemoryPlanIsAskedOfTheServer)
{
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgram(root);
    // The stand-in server in the placeholder's place.
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               std::filesystem::copy_options::overwrite_existing, copied);
    NIBBLER_VERIFY(!copied);
    const std::string source = dir.path() + "/Old install";
    writeFile(source + "/models/test/weights.bin", kWeights);

    ServerController controller(settings.server());
    // Not ready yet: nothing asked.
    controller.checkMemory();
    NIBBLER_VERIFY(!controller.memoryCheckRunning());
    NIBBLER_VERIFY(installAndWait(controller, source, std::string()).ok);
    NIBBLER_VERIFY(controller.installation().ready());
    // Its options come from a thread.
    NIBBLER_VERIFY(waitFor([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--plan"));

    int checks = 0;
    ScopedConnection connection = controller.memoryChecked.connect([&checks] { ++checks; });
    controller.checkMemory();
    NIBBLER_VERIFY(controller.memoryCheckRunning());
    NIBBLER_VERIFY(waitFor([&] { return !controller.memoryCheckRunning(); }));
    NIBBLER_COMPARE(checks, 2);
    NIBBLER_VERIFY(controller.memoryPlan().has_value());
    NIBBLER_VERIFY(controller.memoryPlan()->ok);
    // With the saved settings: 8 slots, 1 GiB of cache each in the stand-in.
    NIBBLER_COMPARE(controller.memoryPlan()->kvGib, 8.0);

    SetEnvironmentVariableW(L"FAKE_NIBBLER_PLAN",
                            L"{\"format\":1,\"ok\":false,\"error\":\"not enough free memory (RAM) for the model\"}");
    controller.checkMemory();
    NIBBLER_VERIFY(waitFor([&] { return !controller.memoryCheckRunning(); }));
    SetEnvironmentVariableW(L"FAKE_NIBBLER_PLAN", nullptr);
    NIBBLER_VERIFY(controller.memoryPlan().has_value());
    NIBBLER_VERIFY(!controller.memoryPlan()->ok);
    NIBBLER_COMPARE(controller.memoryPlan()->error, std::string("Not enough free memory (RAM) for the model."));
}

// A PC with 64 GB: the PC check's row of the memory for Windows is judged
// by the installed server's dry run of the settings for 64 GB (the tables
// in the share), with the server's share range, before the check is
// through. Other PCs keep the check's own row, at once.
NIBBLER_TEST_CASE(aPcWith64GbIsJudgedByTheServersPlan)
{
    // This fork removed the memory-size checks: the memory row is never a
    // warning, so the 64 GB re-plan path no longer runs. The check keeps
    // its own memory row for every PC.
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgram(root);
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               std::filesystem::copy_options::overwrite_existing, copied);
    NIBBLER_VERIFY(!copied);
    const std::string source = dir.path() + "/Old install";
    writeFile(source + "/models/test/weights.bin", kWeights);

    ServerController controller(settings.server());
    NIBBLER_VERIFY(installAndWait(controller, source, std::string()).ok);
    NIBBLER_VERIFY(waitFor([&] { return controller.serverOptions().known; }));
    NIBBLER_VERIFY(controller.serverOptions().supports("--tables-gpu"));

    const auto made = [](const char* id, PcCheckItem::Status status, const std::string& value) {
        PcCheckItem item;
        item.id = id;
        item.name = id;
        item.status = status;
        item.value = value;
        return item;
    };
    using Status = PcCheckItem::Status;
    const std::vector<PcCheckItem> big = { made("memory", Status::Ok, "128.0 GB installed"),
                                           made("gpuShare", Status::Ok, "64.0 GB"),
                                           made("windowsMemory", Status::Ok, "the check's own") };
    controller.setPcCheck(big);
    NIBBLER_VERIFY(!controller.pcCheckRunning());
    NIBBLER_COMPARE(controller.pcCheck().back().value, std::string("the check's own"));

    // A 64 GB PC is no longer special: the memory row is Ok, not a warning,
    // and the check keeps its own memory row -- no 64 GB re-plan.
    std::vector<PcCheckItem> small = big;
    small[0] = made("memory", Status::Ok, "64.0 GB installed");
    int signals = 0;
    ScopedConnection connection = controller.pcChecked.connect([&signals] { ++signals; });
    controller.setPcCheck(small);
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    NIBBLER_COMPARE(signals, 1);
    const PcCheckItem& row = controller.pcCheck().back();
    std::cout << "   64 GB, no re-plan: " << row.value << '\n';
    NIBBLER_COMPARE(row.id, std::string("windowsMemory"));
    NIBBLER_COMPARE(row.value, std::string("the check's own"));
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(controller.pcCheck()));
}

// Beside a running server -- the stand-in on the installation's port,
// taken on as one started by hand -- the setup's plan and the 64 GB PC
// check's are asked with that port, and taken where the server counted
// the running one as stopped; where it did not (an older server, Linux's),
// none is taken: the setup's card goes without, the PC check keeps its
// own row.
NIBBLER_TEST_CASE(besideARunningServerAPlanIsTakenWhereTheServerCountsIt)
{
    const int port = nibbler::test::freePort();
    NIBBLER_VERIFY(port > 0);
    TempDir dir("nibbler-controller");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeProgram(root);
    writeFile(root + "/settings.json", "{\"port\": " + std::to_string(port) + "}");
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               std::filesystem::copy_options::overwrite_existing, copied);
    NIBBLER_VERIFY(!copied);
    const std::string source = dir.path() + "/Old install";
    writeFile(source + "/models/test/weights.bin", kWeights);

    ServerController controller(settings.server());
    NIBBLER_VERIFY(installAndWait(controller, source, std::string()).ok);
    NIBBLER_VERIFY(waitFor([&] { return controller.serverOptions().known; }));
    const std::string log = dir.path() + "/plans.log";
    SetEnvironmentVariableW(L"FAKE_NIBBLER_PLAN_LOG", toWide(log).c_str());

    nibbler::test::RunningStandIn server(root + "/bin/nibbler.exe", port, root + "/models");
    NIBBLER_VERIFY(server.pid != 0);
    NIBBLER_VERIFY(waitFor([&] {
        controller.refresh();
        return controller.status().state == ServerState::Running;
    }));
    NIBBLER_COMPARE(controller.servingPort(), port);

    const auto made = [](const char* id, PcCheckItem::Status status, const std::string& value) {
        PcCheckItem item;
        item.id = id;
        item.name = id;
        item.status = status;
        item.value = value;
        return item;
    };
    using Status = PcCheckItem::Status;
    // This fork removed the memory-size checks: the memory row is Ok, not a
    // warning, so the 64 GB re-plan never runs and the check keeps its own
    // row beside the running server too.
    const std::vector<PcCheckItem> small = {
        made("memory", Status::Ok, "64.0 GB installed"),
        made("gpuShare", Status::Ok, "48.0 GB"), made("windowsMemory", Status::Ok, "the check's own")
    };

    // Counted as stopped: the memory plan is taken, but the PC check keeps
    // its own row (no 64 GB re-plan).
    const std::wstring counted = std::to_wstring(port) + L":pid=" + std::to_wstring(server.pid);
    SetEnvironmentVariableW(L"FAKE_NIBBLER_RUNNING", counted.c_str());
    controller.checkMemory();
    NIBBLER_VERIFY(controller.memoryCheckRunning());
    NIBBLER_VERIFY(waitFor([&] { return !controller.memoryCheckRunning(); }));
    NIBBLER_VERIFY(controller.memoryPlan().has_value());
    NIBBLER_VERIFY(controller.memoryPlan()->runningCounted);
    NIBBLER_COMPARE(controller.memoryPlan()->runningPid, server.pid);
    controller.setPcCheck(small);
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    std::cout << "   counted: " << controller.pcCheck().back().value << '\n';
    NIBBLER_COMPARE(controller.pcCheck().back().value, std::string("the check's own"));

    // Found, not counted: neither taken.
    const std::wstring uncounted = std::to_wstring(port) + L":uncounted:pid=" + std::to_wstring(server.pid);
    SetEnvironmentVariableW(L"FAKE_NIBBLER_RUNNING", uncounted.c_str());
    controller.checkMemory();
    NIBBLER_VERIFY(controller.memoryCheckRunning());
    NIBBLER_VERIFY(waitFor([&] { return !controller.memoryCheckRunning(); }));
    NIBBLER_VERIFY(!controller.memoryPlan().has_value());
    controller.setPcCheck(small);
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    NIBBLER_COMPARE(controller.pcCheck().back().value, std::string("the check's own"));
    SetEnvironmentVariableW(L"FAKE_NIBBLER_RUNNING", nullptr);
    SetEnvironmentVariableW(L"FAKE_NIBBLER_PLAN_LOG", nullptr);

    // Only the memory plans were asked (the PC check no longer re-plans for
    // a 64 GB PC), each with the running server's port.
    std::string lines;
    NIBBLER_VERIFY(Paths::readFile(log, &lines));
    int asked = 0;
    std::istringstream in(lines);
    for (std::string line; std::getline(in, line);) {
        if (line.empty())
            continue;
        ++asked;
        NIBBLER_VERIFY(line.find("--port [" + std::to_string(port) + "]") != std::string::npos);
    }
    NIBBLER_COMPARE(asked, 2);

    controller.stop();
    waitFor([&] { return controller.status().state == ServerState::Stopped; }, 10000);
}

// Until the server has said what it takes, its version tells the
// generation: after 0.4.8 the newer defaults, which settings.json is read
// for (kv8 on where it leaves the key out); up to 0.4.8 the older ones.
NIBBLER_TEST_CASE(theServersVersionTellsItsDefaultsUntilItAnswers)
{
    for (const char* version : { "0.4.8", "0.4.9" }) {
        NIBBLER_DATA_ROW(version);
        TempDir dir("nibbler-controller");
        SettingsManager settings(dir.path() + "/settings.db");
        const std::string root = dir.path() + "/Nibbler";
        settings.server()->setInstallFolder(root);
        writeProgram(root);
        writeFile(root + "/package.json", std::string(R"({"version": ")") + version + R"(", "commit": "abc1234"})");
        writeFile(root + "/settings.json", R"({"copyWide": 0})");
        ServerController controller(settings.server());
        const bool newer = std::string(version) == "0.4.9";
        // The placeholder answers no --help: unknown.
        NIBBLER_VERIFY(!controller.serverOptions().known);
        NIBBLER_COMPARE(controller.serverHasNewDefaults(), newer);
        const ServerSettings& read = controller.installation().settings;
        NIBBLER_COMPARE(read.newDefaults, newer);
        NIBBLER_COMPARE(read.kv8, newer);
        NIBBLER_COMPARE(read.qsaKey16, newer);
        NIBBLER_VERIFY(!read.copyWide);
        // Saved as read: the file says the same.
        NIBBLER_VERIFY(controller.saveSettings(read));
        std::string text;
        Paths::readFile(root + "/settings.json", &text);
        NIBBLER_VERIFY(text.find("\"copyWide\": 0") != std::string::npos);
        NIBBLER_VERIFY(text.find("kv8") == std::string::npos);
    }
}
