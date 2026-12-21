#define NIBBLER_TEST_SUITE "TestHomePage"
// Before anything that brings in windows.h: winsock2 has to come first.
#include "LoopbackHttpServer.h"

#include "NibblerTest.h"
#include "TempDir.h"

#include "app/AppUpdater.h"
#include "app/BuildInfo.h"
#include "app/CardBuilder.h"
#include "app/DisplayText.h"
#include "app/HomePage.h"
#include "app/PageKit.h"
#include "app/ServerController.h"
#include "app/SetupPage.h"
#include "core/MainThread.h"
#include "core/settings/SettingsManager.h"
#include "core/utils/Paths.h"
#include "core/utils/Sha256.h"
#include "core/utils/WideString.h"
#include "server/ServerInstallation.h"
#include "server/ServerProcess.h"
#include "ui/Application.h"
#include "widgets/CheckBox.h"
#include "widgets/InfoBar.h"
#include "widgets/Label.h"
#include "widgets/ProgressBar.h"
#include "widgets/PushButton.h"
#include "widgets/RadioButton.h"
#include "widgets/TextField.h"
#include "widgets/ToggleSwitch.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace nibbler;
using nibbler::test::LoopbackHttpServer;
using nibbler::test::TempDir;

// Home: no hero at the top, the info bar over the cards; the App card
// first -- the application's version and build, its update (checked from
// here, its state in words, Update once a newer version is out), the
// setting to check at the start, where the program and what it keeps are,
// its code -- then the Server card, whose header carries the server's
// state and the load button and fills as the model loads. GitHub is a
// loopback server; nothing is downloaded, installed or started.

namespace {

std::unique_ptr<Application> application;

template <typename T>
void collect(Widget* root, std::vector<T*>& found)
{
    for (Widget* child : root->children()) {
        if (auto* match = dynamic_cast<T*>(child))
            found.push_back(match);
        collect(child, found);
    }
}

// The labels under `root`, depth first: the page's order, top to bottom.
std::vector<std::string> labelTexts(Widget* root)
{
    std::vector<Label*> labels;
    collect(root, labels);
    std::vector<std::string> texts;
    for (const Label* label : labels)
        texts.push_back(label->text());
    return texts;
}

ptrdiff_t indexOf(const std::vector<std::string>& texts, const std::string& text)
{
    const auto it = std::find(texts.begin(), texts.end(), text);
    return it == texts.end() ? -1 : it - texts.begin();
}

PushButton* button(Widget* root, const std::string& text)
{
    std::vector<PushButton*> buttons;
    collect(root, buttons);
    for (PushButton* b : buttons)
        if (b->text() == text)
            return b;
    return nullptr;
}

Label* labelSaying(Widget* root, const std::string& text)
{
    std::vector<Label*> labels;
    collect(root, labels);
    for (Label* label : labels)
        if (label->text() == text)
            return label;
    return nullptr;
}

bool waitFor(const std::function<bool()>& done, int seconds = 20)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() > deadline)
            return false;
        MainThread::drain();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

// A Home with its settings, server and updater, the latest release from
// `server` at /latest.
struct Fixture {
    TempDir dir { "nibbler-home" };
    std::unique_ptr<SettingsManager> settings;
    std::unique_ptr<ServerController> controller;
    std::unique_ptr<AppUpdater> updater;
    std::unique_ptr<HomePage> page;

    explicit Fixture(const LoopbackHttpServer* server, bool withUpdater = true, bool withUi = true)
    {
        settings = std::make_unique<SettingsManager>(dir.path() + "/settings.db");
        settings->server()->setInstallFolder(dir.path() + "/Nibbler");
        controller = std::make_unique<ServerController>(settings->server());
        if (withUpdater) {
            AppUpdater::Config config;
            config.latestUrl = server ? server->url("/latest") : std::string("http://127.0.0.1:1/latest");
            config.currentVersion = "0.1.0";
            config.folder = dir.path() + "/update";
            config.launch = [](const std::string&, const std::string&) {
                AppUpdater::Launch launch;
                launch.error = "no launcher in this test";
                return launch;
            };
            updater = std::make_unique<AppUpdater>(config);
        }
        page = std::make_unique<HomePage>(controller.get(), settings->server(), updater.get(),
                                          withUi ? settings->uiInterface() : nullptr);
    }
    ~Fixture()
    {
        page.reset();
        updater.reset();
    }
};

std::string releaseJson(const LoopbackHttpServer& server, const std::string& tag)
{
    return "{\"tag_name\":\"" + tag
           + "\",\"html_url\":\"https://github.com/HelgeMagnusKeck/Nibbler-App/releases/tag/" + tag
           + "\",\"published_at\":\"2026-12-20T10:00:00Z\",\"assets\":[{\"name\":\"Nibbler-"
           + tag.substr(1) + ".0-arm64.exe\",\"size\":10,\"browser_download_url\":\""
           + server.url("/installer.exe") + "\",\"digest\":\"sha256:" + std::string(64, 'a') + "\"}]}";
}

} // namespace

NIBBLER_INIT_TEST_CASE()
{
    MainThread::adopt();
    application = std::make_unique<Application>("Nibbler test", Size(1000, 800));
}

NIBBLER_CLEANUP_TEST_CASE()
{
    application.reset();
}

NIBBLER_TEST_CASE(theAppCardComesFirst)
{
    Fixture home(nullptr);
    const std::vector<std::string> texts = labelTexts(home.page.get());
    const ptrdiff_t app = indexOf(texts, "App");
    const ptrdiff_t server = indexOf(texts, "Server");
    NIBBLER_VERIFY(app >= 0);
    NIBBLER_VERIFY(server > app);
    // Its rows, in order, all above the server's card.
    ptrdiff_t last = app;
    for (const char* name : { "Version", "Updates", "Look for updates when Nibbler starts", "Location",
                              "Settings and logs", "Source code" }) {
        NIBBLER_DATA_ROW(name);
        const ptrdiff_t at = indexOf(texts, name);
        NIBBLER_VERIFY(at > last);
        NIBBLER_VERIFY(at < server);
        last = at;
    }
}

NIBBLER_TEST_CASE(itSaysWhatTheApplicationIsAndWhereItLives)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    const std::string version = DisplayText::appVersion(BuildInfo::version(), BuildInfo::architecture(),
                                                        BuildInfo::buildDate(), BuildInfo::commit());
    NIBBLER_VERIFY(version.starts_with(std::string(APP_VERSION) + " (arm64)"));
    NIBBLER_VERIFY(labelSaying(page, version) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, Paths::toNative(Paths::executableDir())) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, Paths::toNative(Paths::appData())) != nullptr);
    NIBBLER_VERIFY(labelSaying(page, AppUpdate::kRepositoryUrl) != nullptr);
    NIBBLER_VERIFY(button(page, "Release notes") != nullptr);
    NIBBLER_VERIFY(button(page, "Open on GitHub") != nullptr);
    // Nothing asked yet.
    NIBBLER_VERIFY(labelSaying(page, "Not checked since Nibbler started.") != nullptr);
    NIBBLER_VERIFY(!button(page, "Check for updates")->isHidden());
    NIBBLER_VERIFY(button(page, "Update")->isHidden());
    NIBBLER_VERIFY(button(page, "Cancel")->isHidden());
}

NIBBLER_TEST_CASE(aCheckFromHomeShowsTheAnswer)
{
    std::string latest;
    LoopbackHttpServer server([&latest](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        reply.body = latest;
        return reply;
    });
    Fixture home(&server);
    Widget* page = home.page.get();

    // A newer version: said with its day, and Update offered.
    latest = releaseJson(server, "v9.0.0");
    PushButton* check = button(page, "Check for updates");
    NIBBLER_VERIFY(check != nullptr);
    check->clicked.emit();
    NIBBLER_COMPARE(check->text(), std::string("Checking"));
    NIBBLER_VERIFY(!check->isEnabled());
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Version 9.0.0 is available, released 20 December 2026.") != nullptr);
    NIBBLER_VERIFY(check->isEnabled());
    NIBBLER_COMPARE(check->text(), std::string("Check for updates"));
    NIBBLER_VERIFY(!button(page, "Update")->isHidden());

    // The same version as this one: up to date, no Update.
    latest = releaseJson(server, "v0.1.0");
    check->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Nibbler is up to date.") != nullptr);
    NIBBLER_VERIFY(button(page, "Update")->isHidden());

    // GitHub's answer no release: why, in words.
    latest = "<html>";
    check->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return !home.updater->busy(); }));
    NIBBLER_VERIFY(labelSaying(page, "Could not check for updates: GitHub's answer is not a release (not JSON).")
                   != nullptr);
}

NIBBLER_TEST_CASE(theCheckAtStartIsASettingOfItsOwn)
{
    Fixture home(nullptr);
    std::vector<ToggleSwitch*> toggles;
    collect(home.page.get(), toggles);
    // The App card's comes first, the Server card's Network part's (the
    // local network) next, the Setup card's (load the model at start)
    // last.
    NIBBLER_COMPARE(toggles.size(), size_t(3));
    if (toggles.size() != 3)
        return;
    home.page->show();
    NIBBLER_VERIFY(toggles[0]->isOn());
    const bool loadOnStart = home.settings->server()->startOnLaunch();
    toggles[0]->setOn(false);
    NIBBLER_VERIFY(!home.settings->uiInterface()->checkUpdatesOnStart());
    NIBBLER_COMPARE(home.settings->server()->startOnLaunch(), loadOnStart);
    toggles[0]->setOn(true);
    NIBBLER_VERIFY(home.settings->uiInterface()->checkUpdatesOnStart());
}

NIBBLER_TEST_CASE(withoutAnUpdaterThereIsNoUpdateRow)
{
    Fixture home(nullptr, /*withUpdater=*/false, /*withUi=*/false);
    const std::vector<std::string> texts = labelTexts(home.page.get());
    NIBBLER_VERIFY(indexOf(texts, "App") >= 0);
    NIBBLER_VERIFY(indexOf(texts, "Version") >= 0);
    NIBBLER_COMPARE(indexOf(texts, "Updates"), ptrdiff_t(-1));
    NIBBLER_COMPARE(indexOf(texts, "Look for updates when Nibbler starts"), ptrdiff_t(-1));
    // The server's own update button is the only one left of that name.
    std::vector<PushButton*> buttons;
    collect(home.page.get(), buttons);
    NIBBLER_COMPARE(std::count_if(buttons.begin(), buttons.end(),
                                  [](const PushButton* b) { return b->text() == "Check for updates"; }),
                    ptrdiff_t(1));
    NIBBLER_VERIFY(button(home.page.get(), "Update") == nullptr);
}

namespace {

// The Server card's header: the part that holds the "Server" title.
CardPart* serverHeader(Widget* page)
{
    std::vector<Label*> labels;
    collect(page, labels);
    for (Label* label : labels)
        if (label->text() == "Server")
            if (auto* part = dynamic_cast<CardPart*>(label->parentWidget()))
                return part;
    return nullptr;
}

ServerStatus starting(double progress)
{
    ServerStatus status;
    status.state = ServerState::Starting;
    status.phase = progress >= 0 ? "Loading the model" : "Starting the server";
    status.loadProgress = progress;
    return status;
}

// Right of a header's last control: its margin and the chevron's room
// (CardBuilder::header() on a card that opens and closes).
constexpr int kHeaderEdge = CardBuilder::kSide - 8 + ExpanderHeader::kChevronRoom;

// Where a widget ends at the right, in its parent.
int endOf(const Widget* widget)
{
    return widget->geometry().x + widget->geometry().width;
}

// Lays the page out at `width`, as a window that wide would.
void layOut(HomePage& page, int width)
{
    page.setGeometry(Rect(0, 0, width, 2400));
    page.activateLayout();
}

} // namespace

NIBBLER_TEST_CASE(noHeroAtTheTopAndTheInfoBarOverTheCards)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    // Neither the mark, nor the name under it, nor a progress bar.
    std::vector<AppMark*> marks;
    collect(page, marks);
    NIBBLER_COMPARE(marks.size(), size_t(0));
    NIBBLER_COMPARE(indexOf(labelTexts(page), "Nibbler"), ptrdiff_t(-1));
    std::vector<ProgressBar*> bars;
    collect(page, bars);
    NIBBLER_COMPARE(bars.size(), size_t(0));
    // The info bar stays, above the cards: with no server installed it
    // asks for the repair.
    std::vector<InfoBar*> infos;
    collect(page, infos);
    NIBBLER_COMPARE(infos.size(), size_t(1));
    NIBBLER_VERIFY(!infos.front()->isHidden());
    NIBBLER_COMPARE(infos.front()->action(), std::string("Repair"));
    std::vector<Widget*> all;
    collect(page, all);
    const auto at = [&all](const Widget* w) { return std::find(all.begin(), all.end(), w) - all.begin(); };
    NIBBLER_VERIFY(at(infos.front()) < at(labelSaying(page, "App")));
}

NIBBLER_TEST_CASE(theServerHeaderHoldsTheStateAndTheLoadButton)
{
    Fixture home(nullptr);
    Widget* page = home.page.get();
    CardPart* header = serverHeader(page);
    NIBBLER_VERIFY(header != nullptr);
    // The title, the state after it, the button at the right: in that
    // order, and nothing else.
    const std::vector<Widget*> children = header->children();
    NIBBLER_COMPARE(children.size(), size_t(3));
    auto* title = dynamic_cast<Label*>(children[0]);
    auto* status = dynamic_cast<Label*>(children[1]);
    auto* toggle = dynamic_cast<PushButton*>(children[2]);
    NIBBLER_VERIFY(title && status && toggle);
    NIBBLER_COMPARE(title->text(), std::string("Server"));
    NIBBLER_COMPARE(status->text(),
                    DisplayText::statusLine(home.controller->status(), home.controller->servingPort()));
    NIBBLER_COMPARE(status->textRole(), TextRole::Secondary);
    NIBBLER_VERIFY(!status->wordWrap());
    NIBBLER_COMPARE(toggle->text(), std::string("Load the model"));
    NIBBLER_COMPARE(toggle->kind(), PushButton::Kind::Accent);
    // Nothing installed: nothing to load.
    NIBBLER_VERIFY(!toggle->isEnabled());

    // Laid out: the title and the state on one line, the button at the
    // right edge, all three centred on it.
    layOut(*home.page, 1000);
    NIBBLER_VERIFY(header->width() > 0);
    NIBBLER_VERIFY(status->geometry().x >= endOf(title));
    NIBBLER_VERIFY(toggle->geometry().x >= endOf(status));
    // Right of it the chevron's room: the card opens and closes.
    NIBBLER_COMPARE(header->width() - endOf(toggle), kHeaderEdge);
    NIBBLER_VERIFY(dynamic_cast<ExpanderHeader*>(header) != nullptr);
    const auto middle = [](const Widget* w) { return w->geometry().y + w->geometry().height / 2; };
    NIBBLER_VERIFY(std::abs(middle(title) - middle(toggle)) <= 1);
    NIBBLER_VERIFY(std::abs(middle(status) - middle(toggle)) <= 1);
    // The state on the title's baseline: its text at the bottom of a box
    // that ends 2 px above the title's, as the benchmark headers' figures.
    const auto bottom = [](const Widget* w) { return w->geometry().y + w->geometry().height; };
    NIBBLER_COMPARE(bottom(title) - bottom(status), 2);
    NIBBLER_VERIFY((status->alignment() & AlignBottom) != 0);
}

NIBBLER_TEST_CASE(theHeaderFillsAsTheModelLoads)
{
    Fixture home(nullptr);
    layOut(*home.page, 1000);
    CardPart* header = serverHeader(home.page.get());
    NIBBLER_VERIFY(header != nullptr);
    NIBBLER_COMPARE(header->progress(), -1.0);
    PushButton* toggle = button(home.page.get(), "Load the model");
    NIBBLER_VERIFY(toggle != nullptr);

    // A start that knows how far it is: the fill follows it, and the
    // button unloads.
    for (const double progress : { 0.1, 0.45, 0.9 }) {
        NIBBLER_DATA_ROW(std::to_string(progress));
        home.controller->statusChanged.emit(starting(progress));
        NIBBLER_COMPARE(header->progress(), progress);
        NIBBLER_COMPARE(toggle->text(), std::string("Unload the model"));
        NIBBLER_VERIFY(labelSaying(home.page.get(), DisplayText::statusLine(starting(progress), 8085)));
    }
    // One that cannot say yet, a stop, running, stopped, failed: no fill.
    ServerStatus stopping;
    stopping.state = ServerState::Stopping;
    stopping.phase = "Stopping";
    ServerStatus running;
    running.state = ServerState::Running;
    ServerStatus failed;
    failed.state = ServerState::Failed;
    failed.error = "The server stopped.";
    for (const ServerStatus& status : { starting(-1.0), stopping, running, ServerStatus(), failed }) {
        NIBBLER_DATA_ROW(DisplayText::statusTitle(status));
        home.controller->statusChanged.emit(starting(0.5));
        home.controller->statusChanged.emit(status);
        NIBBLER_COMPARE(header->progress(), -1.0);
    }
}

NIBBLER_TEST_CASE(aLongStateDoesNotPushTheButtonOff)
{
    Fixture home(nullptr);
    CardPart* header = serverHeader(home.page.get());
    NIBBLER_VERIFY(header != nullptr);
    ServerStatus failed;
    failed.state = ServerState::Failed;
    failed.error = "The server could not be started: the NVIDIA driver is older than the one it needs, "
                   "and its log says a great deal more than fits on one line of any window";
    home.controller->statusChanged.emit(failed);
    const std::vector<Widget*> children = header->children();
    auto* status = dynamic_cast<Label*>(children[1]);
    auto* toggle = dynamic_cast<PushButton*>(children[2]);
    NIBBLER_VERIFY(status && toggle);
    for (const int width : { 1000, 700, 520 }) {
        NIBBLER_DATA_ROW(std::to_string(width));
        layOut(*home.page, width);
        // The button whole, at the right edge; the state cut short on one
        // line before it.
        NIBBLER_COMPARE(toggle->geometry().width, toggle->sizeHint().width);
        NIBBLER_COMPARE(header->width() - endOf(toggle), kHeaderEdge);
        NIBBLER_VERIFY(endOf(status) <= toggle->geometry().x);
        NIBBLER_VERIFY(status->geometry().width < status->sizeHint().width);
        NIBBLER_COMPARE(status->visibleLines().size(), size_t(1));
        // The title is never the one cut short.
        auto* title = dynamic_cast<Label*>(children[0]);
        NIBBLER_COMPARE(title->geometry().width, title->sizeHint().width);
    }
}

// ---------------------------------------------------------------------
// The setup's Model step and the choice of checkpoint
// ---------------------------------------------------------------------

namespace {

void writeText(const std::string& path, const std::string& text)
{
    Paths::makePath(Paths::parentDir(path));
    Paths::writeFileAtomically(path, text);
}

std::string fileEntry(const std::string& dir, const std::string& name, const std::string& body)
{
    return R"({"dir": ")" + dir + R"(", "name": ")" + name + R"(", "size": )"
         + std::to_string(body.size()) + R"(, "sha256": ")" + Sha256::hex(body.data(), body.size())
         + R"(", "source": {"repo": "example/)" + dir + R"(", "commit": "0123456789abcdef", )"
         + R"("path": ")" + name + R"("}})";
}

const std::string kNvidiaShard(3000, 'n');
// The other checkpoint older server packages offered (11 shards), no
// longer supported.
const std::string kOlderShard(2000, 'r');
const std::string kDrafter(500, 'd');

// The models.json of a server package: as packages have it now (NVIDIA's
// checkpoint in "files" and as the one choice), as packages from 0.3.1
// had it (a second choice, the older checkpoint, in "files" as well), or
// as packages before them (no choice, the older checkpoint in "files").
enum class Package { Current, WithOlder, BeforeChoice };

void writeManifest(const std::string& root, Package package)
{
    const std::string nvidia = fileEntry("qwen4-nvfp4", "model-00001-of-00004.safetensors", kNvidiaShard);
    const std::string older = fileEntry("qwen4-nvfp4", "model-00001-of-00011.safetensors", kOlderShard);
    std::string json = R"({"format": 1, "files": [)" + fileEntry("dflash2", "model.safetensors", kDrafter)
                     + ", " + (package == Package::Current ? nvidia : older) + "]";
    if (package != Package::BeforeChoice)
        json += R"(, "checkpoints": {"dir": "qwen4-nvfp4", "default": "nvidia", "choices": [)"
                R"({"id": "nvidia", "name": "NVIDIA", "detail": "NVIDIA's own quantization.", "files": [)"
              + nvidia + "]}";
    if (package == Package::WithOlder)
        json += R"(, {"id": "older", "name": "Older", "detail": "The one used until now.", "files": [)" + older
              + "]}";
    if (package != Package::BeforeChoice)
        json += "]}";
    writeText(root + "/models.json", json + "}");
}

// Shown on the page: itself and every widget up to `root` not hidden.
bool shown(const Widget* widget, const Widget* root)
{
    for (const Widget* w = widget; w; w = w->parentWidget()) {
        if (w->isHidden())
            return false;
        if (w == root)
            return true;
    }
    return false;
}

RadioButton* radio(Widget* root, const std::string& text)
{
    std::vector<RadioButton*> buttons;
    collect(root, buttons);
    for (RadioButton* b : buttons)
        if (b->text() == text)
            return b;
    return nullptr;
}

bool anyLabelStartsWith(Widget* root, const std::string& start, bool mustBeShown)
{
    std::vector<Label*> labels;
    collect(root, labels);
    for (const Label* label : labels)
        if (label->text().rfind(start, 0) == 0 && (!mustBeShown || shown(label, root)))
            return true;
    return false;
}

} // namespace

// The Model step offers no choice of checkpoint: only NVIDIA's is
// installed, also where an older package's models.json offers another.
// An installation with only that other one has no model in place; the
// download is NVIDIA's, and once it is in place the other's files are gone
// from Nibbler's folder.
NIBBLER_TEST_CASE(theSetupOffersOnlyTheDefaultCheckpoint)
{
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeText(root + "/bin/nibbler.exe", "not a program");
    writeText(root + "/package.json", R"({"version": "0.3.1", "commit": "abc1234"})");
    writeManifest(root, Package::BeforeChoice);

    ServerController controller(settings.server());
    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::ModelStep);
    page.activateLayout();
    NIBBLER_VERIFY(!controller.installation().manifest->checkpoints);
    NIBBLER_VERIFY(radio(&page, "NVIDIA") == nullptr);
    NIBBLER_VERIFY(!anyLabelStartsWith(&page, "Recommended", true));
    NIBBLER_VERIFY(shown(radio(&page, "Download the model"), &page));
    NIBBLER_VERIFY(shown(button(&page, "Download"), &page));

    // A package that offers the older checkpoint too: NVIDIA's only, and
    // no choice shown.
    for (const Package package : { Package::WithOlder, Package::Current }) {
        NIBBLER_DATA_ROW(package == Package::WithOlder ? "with the older one" : "current");
        writeManifest(root, package);
        controller.reinspect();
        page.activateLayout();
        const auto& manifest = controller.installation().manifest;
        NIBBLER_VERIFY(manifest && manifest->checkpoints);
        NIBBLER_COMPARE(manifest->checkpoints->choices.size(), size_t(1));
        NIBBLER_COMPARE(controller.installation().checkpoint, std::string("nvidia"));
        NIBBLER_VERIFY(radio(&page, "Older") == nullptr);
        NIBBLER_VERIFY(!shown(radio(&page, "NVIDIA"), &page));
        NIBBLER_VERIFY(!anyLabelStartsWith(&page, "Recommended", true));
        NIBBLER_VERIFY(!anyLabelStartsWith(&page, "NVIDIA's own quantization.", true));
        // The download is NVIDIA's.
        NIBBLER_VERIFY(anyLabelStartsWith(&page, DisplayText::bytes(3500) + " from Hugging Face", true));
        NIBBLER_VERIFY(shown(button(&page, "Download"), &page));
    }

    // The older checkpoint in Nibbler's folder, as an older package's
    // setup left it: no model in place, the download offered.
    writeManifest(root, Package::WithOlder);
    const std::string olderShard = root + "/models/qwen4-nvfp4/model-00001-of-00011.safetensors";
    writeText(olderShard, kOlderShard);
    writeText(root + "/models/dflash2/model.safetensors", kDrafter);
    controller.reinspect();
    page.activateLayout();
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(shown(radio(&page, "Download the model"), &page));
    NIBBLER_VERIFY(anyLabelStartsWith(&page, DisplayText::bytes(3000) + " still to get from Hugging Face", true));
    NIBBLER_VERIFY(!button(&page, "Next")->isEnabled());
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);

    // NVIDIA's files from a folder: in place, and the older shard gone.
    const std::string source = dir.path() + "/Mine";
    writeText(source + "/model-00001-of-00004.safetensors", kNvidiaShard);
    bool finished = false;
    ScopedConnection connection =
        controller.modelInstallFinished.connect([&](const ModelInstallResult&) { finished = true; });
    NIBBLER_VERIFY(!controller.installModels(source, "older"));
    NIBBLER_VERIFY(controller.installModels(source));
    NIBBLER_VERIFY(waitFor([&finished] { return finished; }));
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_COMPARE(controller.installation().checkpoint, std::string("nvidia"));
    NIBBLER_VERIFY(Paths::isFile(root + "/models/qwen4-nvfp4/model-00001-of-00004.safetensors"));
    NIBBLER_VERIFY(!Paths::isFile(olderShard));
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(!shown(radio(&page, "NVIDIA"), &page));
    NIBBLER_VERIFY(button(&page, "Next")->isEnabled());
}

namespace {

const std::string kSideFile(700, 'w');

CheckBox* checkBox(Widget* root, const std::string& text)
{
    std::vector<CheckBox*> boxes;
    collect(root, boxes);
    for (CheckBox* box : boxes)
        if (box->text() == text)
            return box;
    return nullptr;
}

bool installAndWait(ServerController& controller, const std::string& source)
{
    bool finished = false;
    bool ok = false;
    ScopedConnection connection = controller.modelInstallFinished.connect([&](const ModelInstallResult& r) {
        ok = r.ok;
        finished = true;
    });
    if (!controller.installModels(source))
        return false;
    return waitFor([&finished] { return finished; }) && ok;
}

} // namespace

// The Model step's choice of the dense W4 side file, where models.json
// has one: ticked by default, its size in the download; unticked, saved at
// once (settings.json "w4": false), the model is in place without it and
// a file there stays; ticked again, the step offers its download -- a
// Download, not a Resume -- and Next waits for it.
NIBBLER_TEST_CASE(theSetupLetsTheSideFileBeLeftOut)
{
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    writeText(root + "/bin/nibbler.exe", "not a program");
    writeText(root + "/package.json", R"({"version": "0.4.9", "commit": "abc1234"})");
    writeManifest(root, Package::Current);
    {
        std::string manifest;
        Paths::readFile(root + "/models.json", &manifest);
        manifest.replace(manifest.find("], \"checkpoints\""), 1,
                         ", " + fileEntry("w4", "dense-nvfp4.safetensors", kSideFile) + "]");
        writeText(root + "/models.json", manifest);
    }

    ServerController controller(settings.server());
    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::ModelStep);
    page.activateLayout();
    CheckBox* side = checkBox(&page, "4-bit side file for faster writing");
    NIBBLER_VERIFY(side && shown(side, &page));
    NIBBLER_VERIFY(side->isChecked());
    // Beside it, always, what going without it costs.
    NIBBLER_VERIFY(shown(labelSaying(&page, DisplayText::sideFile(true, false, 700, true)), &page));
    NIBBLER_VERIFY(DisplayText::sideFile(true, false, 700, true)
                   == DisplayText::bytes(700) + " from Hugging Face, with the model's files. "
                          + DisplayText::sideFileCost());
    NIBBLER_VERIFY(labelSaying(&page, DisplayText::sideFile(true, false, 700, true))->textRole() == TextRole::Secondary);
    // NVIDIA's shard, the drafter and the side file.
    NIBBLER_VERIFY(anyLabelStartsWith(&page, DisplayText::bytes(3500 + 700) + " from Hugging Face", true));
    // The setup's window still has room for an info bar of two lines.
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);

    // Unticked: saved at once, and the download is the rest.
    side->setChecked(false);
    page.activateLayout();
    NIBBLER_VERIFY(!controller.installation().sideFileWanted());
    NIBBLER_VERIFY(!ServerInstallation::readSettings(controller.layout()).w4);
    // Beside it, what that costs, as a warning.
    const std::string offLine = DisplayText::sideFile(false, false, 700, true) + " " + DisplayText::sideFileOffWarning();
    NIBBLER_VERIFY(offLine.find("13-20 % slower") != std::string::npos);
    NIBBLER_VERIFY(shown(labelSaying(&page, offLine), &page));
    NIBBLER_VERIFY(labelSaying(&page, offLine)->textRole() == TextRole::Caution);
    NIBBLER_VERIFY(anyLabelStartsWith(&page, DisplayText::bytes(3500) + " from Hugging Face", true));
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);

    // The model from a folder without the side file: in place, Next on.
    const std::string source = dir.path() + "/Earlier";
    writeText(source + "/model-00001-of-00004.safetensors", kNvidiaShard);
    writeText(source + "/model.safetensors", kDrafter);
    NIBBLER_VERIFY(installAndWait(controller, source));
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(button(&page, "Next")->isEnabled());
    NIBBLER_VERIFY(!side->isChecked());
    NIBBLER_VERIFY(side->isEnabled());

    // Ticked again: needed, so the step offers its download, and waits.
    side->setChecked(true);
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().sideFileWanted());
    NIBBLER_VERIFY(!controller.installation().modelsComplete());
    NIBBLER_VERIFY(!shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(anyLabelStartsWith(&page, DisplayText::bytes(700) + " still to get from Hugging Face", true));
    PushButton* download = button(&page, "Download");
    NIBBLER_VERIFY(download && shown(download, &page) && download->isEnabled());
    NIBBLER_VERIFY(button(&page, "Resume") == nullptr || !shown(button(&page, "Resume"), &page));
    NIBBLER_VERIFY(!button(&page, "Next")->isEnabled());
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);

    // Its file found: in place with it.
    writeText(source + "/dense-nvfp4.safetensors", kSideFile);
    NIBBLER_VERIFY(installAndWait(controller, source));
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_VERIFY(shown(labelSaying(&page, DisplayText::sideFile(true, true, 700, true)), &page));
    NIBBLER_VERIFY(button(&page, "Next")->isEnabled());

    // Unticked with the file there: it stays, unused, and the model is in
    // place as it is.
    side->setChecked(false);
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_VERIFY(Paths::isFile(root + "/models/w4/dense-nvfp4.safetensors"));
    NIBBLER_VERIFY(anyLabelStartsWith(&page, "Not used: the file (" + DisplayText::bytes(700)
                                                 + ") stays in the models folder. " + DisplayText::sideFileOffWarning(),
                                      true));
    NIBBLER_VERIFY(button(&page, "Next")->isEnabled());

    // Home, the model in place without the side file: its Server card says
    // what that costs, with the way to the setup.
    {
        HomePage home(&controller, settings.server(), nullptr, nullptr);
        home.setGeometry(Rect(0, 0, 900, 1200));
        home.activateLayout();
        auto* header = static_cast<ExpanderHeader*>(serverHeader(&home));
        Label* name = labelSaying(&home, DisplayText::sideFileOffTitle());
        NIBBLER_VERIFY(header && name);
        if (header && name) {
            auto* part = static_cast<CardPart*>(name->parentWidget()->parentWidget());
            NIBBLER_VERIFY(!header->leavesOut(part));
            NIBBLER_VERIFY(shown(labelSaying(&home, DisplayText::sideFileOffDetail()), &home));
            NIBBLER_VERIFY(DisplayText::sideFileOffDetail().find("13-20 %") != std::string::npos);
            int asked = 0;
            ScopedConnection connection = home.sideFileRequested.connect([&asked] { ++asked; });
            PushButton* open = button(&home, "Open the setup");
            NIBBLER_VERIFY(open && shown(open, &home));
            if (open)
                open->clicked.emit();
            NIBBLER_COMPARE(asked, 1);
            // On again: needed, so missing -- Home's Repair says that --
            // and the note goes.
            NIBBLER_VERIFY(controller.setSideFileWanted(true));
            home.activateLayout();
            NIBBLER_VERIFY(header->leavesOut(part));
            NIBBLER_VERIFY(controller.setSideFileWanted(false));
            home.activateLayout();
            NIBBLER_VERIFY(!header->leavesOut(part));
        }
    }
    // Home, a checkpoint's shard as settings.json's W4 file (as a file
    // dialog once let it be picked): as slow as the side file off, said in
    // its own words, with the way to the W4 settings rather than the setup.
    {
        NIBBLER_VERIFY(controller.setSideFileWanted(true));
        ServerSettings wrong = ServerInstallation::readSettings(controller.layout());
        wrong.w4File = source + "/model-00001-of-00004.safetensors";
        NIBBLER_VERIFY(controller.saveSettings(wrong));
        NIBBLER_VERIFY(controller.installation().modelsComplete());
        NIBBLER_VERIFY(controller.installation().w4FileWrong());
        NIBBLER_VERIFY(controller.installation().w4FileProblem.find("This is not the W4 side file: it has 3,000 bytes")
                       == 0);
        HomePage home(&controller, settings.server(), nullptr, nullptr);
        home.setGeometry(Rect(0, 0, 900, 1200));
        home.activateLayout();
        auto* header = static_cast<ExpanderHeader*>(serverHeader(&home));
        Label* name = labelSaying(&home, DisplayText::w4FileWrongTitle());
        Label* off = labelSaying(&home, DisplayText::sideFileOffTitle());
        NIBBLER_VERIFY(header && name && off);
        if (header && name && off) {
            auto* part = static_cast<CardPart*>(name->parentWidget()->parentWidget());
            auto* offPart = static_cast<CardPart*>(off->parentWidget()->parentWidget());
            NIBBLER_VERIFY(!header->leavesOut(part));
            NIBBLER_VERIFY(header->leavesOut(offPart));
            NIBBLER_VERIFY(shown(labelSaying(&home, DisplayText::w4FileWrongDetail()), &home));
            int asked = 0;
            ScopedConnection connection = home.w4FileRequested.connect([&asked] { ++asked; });
            PushButton* open = button(&home, "Open the W4 settings");
            NIBBLER_VERIFY(open && shown(open, &home));
            if (open)
                open->clicked.emit();
            NIBBLER_COMPARE(asked, 1);
            // The side file itself: the note goes.
            wrong.w4File = root + "/models/w4/dense-nvfp4.safetensors";
            NIBBLER_VERIFY(controller.saveSettings(wrong));
            NIBBLER_VERIFY(!controller.installation().w4FileWrong());
            home.activateLayout();
            NIBBLER_VERIFY(header->leavesOut(part));
            // Its folder, as settings.json may hold one: no note either.
            wrong.w4File = root + "/models/w4";
            NIBBLER_VERIFY(controller.saveSettings(wrong));
            NIBBLER_VERIFY(!controller.installation().w4FileWrong());
            // A shard again, and the side file off: the off note alone.
            wrong.w4File = source + "/model-00001-of-00004.safetensors";
            NIBBLER_VERIFY(controller.saveSettings(wrong));
            NIBBLER_VERIFY(controller.setSideFileWanted(false));
            NIBBLER_VERIFY(!controller.installation().w4FileWrong());
            home.activateLayout();
            NIBBLER_VERIFY(header->leavesOut(part));
            NIBBLER_VERIFY(!header->leavesOut(offPart));
        }
        wrong = ServerInstallation::readSettings(controller.layout());
        wrong.w4File.clear();
        NIBBLER_VERIFY(controller.saveSettings(wrong));
        NIBBLER_VERIFY(!controller.installation().sideFileWanted());
    }
    // The setup straight at the side file, as Home's button asks.
    page.showStep(SetupPage::PcStep);
    page.showSideFile();
    page.activateLayout();
    NIBBLER_COMPARE(static_cast<int>(page.currentStep()), static_cast<int>(SetupPage::ModelStep));
    NIBBLER_VERIFY(shown(side, &page));

    // A manifest without a side file: no choice to make.
    writeManifest(root, Package::Current);
    controller.reinspect();
    page.activateLayout();
    NIBBLER_VERIFY(!shown(side, &page));
}

namespace {

// A port of the system's choosing that nothing listens on, so that runs
// at once do not collide.
int freePort()
{
    WSADATA data;
    WSAStartup(MAKEWORD(2, 2), &data);
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int port = 0;
    if (s != INVALID_SOCKET && bind(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0) {
        int length = sizeof(address);
        getsockname(s, reinterpret_cast<sockaddr*>(&address), &length);
        port = ntohs(address.sin_port);
    }
    if (s != INVALID_SOCKET)
        closesocket(s);
    WSACleanup();
    return port;
}

// Ends the stand-in server a test started, however the test ends.
struct StopAtEnd {
    ServerController& controller;
    ~StopAtEnd()
    {
        if (!controller.serverActive())
            return;
        controller.stop();
        waitFor([this] { return !controller.serverActive(); });
    }
};

const InfoBar* shownInfoBar(Widget* root)
{
    std::vector<InfoBar*> bars;
    collect(root, bars);
    for (const InfoBar* bar : bars)
        if (shown(bar, root))
            return bar;
    return nullptr;
}

} // namespace

// The server's package updated under a loaded model of the older
// checkpoint, which the new package no longer supports: the model is not
// in place, and NVIDIA's files from a folder of the user's own unload the
// model first -- said beside the button, Next waiting -- then the job
// takes them and removes the older checkpoint's files.
NIBBLER_TEST_CASE(theOlderCheckpointLoadedIsReplacedAfterTheModelIsUnloaded)
{
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    Paths::makePath(root + "/bin");
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               copied);
    NIBBLER_VERIFY(!copied);
    writeText(root + "/package.json", R"({"version": "0.3.0", "commit": "abc1234"})");
    writeText(root + "/settings.json", "{\"port\": " + std::to_string(freePort()) + "}");
    writeManifest(root, Package::BeforeChoice);
    const std::string olderShard = root + "/models/qwen4-nvfp4/model-00001-of-00011.safetensors";
    const std::string nvidiaShard = root + "/models/qwen4-nvfp4/model-00001-of-00004.safetensors";

    // The older checkpoint in place, from an earlier installation, and loaded.
    const std::string earlier = dir.path() + "/Earlier";
    writeText(earlier + "/model-00001-of-00011.safetensors", kOlderShard);
    writeText(earlier + "/model.safetensors", kDrafter);
    ServerController controller(settings.server());
    StopAtEnd stopAtEnd { controller };
    int jobs = 0;
    ModelInstallResult result;
    ScopedConnection connection = controller.modelInstallFinished.connect([&](const ModelInstallResult& r) {
        result = r;
        ++jobs;
    });
    NIBBLER_VERIFY(controller.installModels(earlier));
    NIBBLER_VERIFY(waitFor([&jobs] { return jobs == 1; }));
    NIBBLER_VERIFY(controller.installation().ready());
    controller.start();
    NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Running; }, 30));

    // The package now: NVIDIA's checkpoint only.
    writeText(root + "/package.json", R"({"version": "0.4.10", "commit": "abc1234"})");
    writeManifest(root, Package::Current);
    controller.reinspect();
    NIBBLER_VERIFY(controller.status().state == ServerState::Running);
    NIBBLER_VERIFY(!controller.installation().modelsComplete());

    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::ModelStep);
    page.activateLayout();
    NIBBLER_VERIFY(!shown(radio(&page, "NVIDIA"), &page));
    NIBBLER_VERIFY(!shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(!button(&page, "Next")->isEnabled());
    radio(&page, "Use model files I already have")->setChecked(true);
    page.activateLayout();

    // The folder with NVIDIA's files, as Hugging Face has them -- no
    // drafter, which is in place --, taken into Nibbler's folder.
    const std::string mine = dir.path() + "/Mine/nvidia";
    writeText(mine + "/model-00001-of-00004.safetensors", kNvidiaShard);
    page.useModelFolder(mine);
    NIBBLER_VERIFY(waitFor([&] { return !controller.modelSourceScanning(); }));
    page.activateLayout();
    std::vector<CheckBox*> boxes;
    collect(static_cast<Widget*>(&page), boxes);
    CheckBox* copyInto = nullptr;
    for (CheckBox* box : boxes)
        if (box->text() == "Copy them into Nibbler's folder")
            copyInto = box;
    NIBBLER_VERIFY(copyInto && shown(copyInto, &page) && !copyInto->isChecked());
    copyInto->setChecked(true);
    page.activateLayout();
    NIBBLER_VERIFY(shown(labelSaying(&page, "Found the one file still needed (" + DisplayText::bytes(3000)
                                                + "). It is checked as it is taken."),
                         &page));
    // The model is loaded: said beside the button, and no obstacle.
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model is loaded: it is unloaded first."), &page));
    NIBBLER_VERIFY(shownInfoBar(&page) == nullptr);
    PushButton* use = button(&page, "Use these files");
    NIBBLER_VERIFY(use && shown(use, &page) && use->isEnabled());
    NIBBLER_VERIFY(!button(&page, "Next")->isEnabled());
    std::cout << "   Model step, the older checkpoint replaced from a folder with the model loaded: "
              << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);

    // One click: the model is unloaded, then the job runs.
    use->clicked.emit();
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopping);
    NIBBLER_VERIFY(!controller.installing());
    NIBBLER_VERIFY(shown(labelSaying(&page, "Unloading the model"), &page));
    NIBBLER_VERIFY(waitFor([&jobs] { return jobs == 2; }));
    NIBBLER_VERIFY(result.ok);
    NIBBLER_COMPARE(result.copied + result.linked, 1);
    NIBBLER_COMPARE(result.kept, 1);
    NIBBLER_COMPARE(result.downloaded, 0);
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopped);

    // NVIDIA's is the one in place; the older shard is gone.
    page.activateLayout();
    NIBBLER_VERIFY(controller.installation().modelsComplete());
    NIBBLER_COMPARE(controller.installation().checkpoint, std::string("nvidia"));
    NIBBLER_VERIFY(Paths::isFile(nvidiaShard));
    NIBBLER_VERIFY(!Paths::isFile(olderShard));
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model is in place"), &page));
    NIBBLER_VERIFY(shownInfoBar(&page) == nullptr);
    NIBBLER_VERIFY(!shown(labelSaying(&page, "The model is loaded: it is unloaded first."), &page));
    NIBBLER_VERIFY(button(&page, "Next")->isEnabled());
}

// ---------------------------------------------------------------------
// The setup's last step and the memory the model takes
// ---------------------------------------------------------------------

// The last step says whether the model fits this PC's memory, from the
// server's dry run (the stand-in server's): a plan that fits; one that
// says no, with the server's words, which unticks "Load the model now"
// and keeps the step within the setup's window.
NIBBLER_TEST_CASE(theSetupsLastStepSaysWhetherTheModelFits)
{
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    Paths::makePath(root + "/bin");
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               copied);
    NIBBLER_VERIFY(!copied);
    writeText(root + "/package.json", R"({"version": "0.4.3", "commit": "abc1234"})");
    writeManifest(root, Package::Current);
    const std::string source = dir.path() + "/Earlier";
    writeText(source + "/model-00001-of-00004.safetensors", kNvidiaShard);
    writeText(source + "/model.safetensors", kDrafter);

    ServerController controller(settings.server());
    bool finished = false;
    ScopedConnection connection =
        controller.modelInstallFinished.connect([&](const ModelInstallResult&) { finished = true; });
    NIBBLER_VERIFY(controller.installModels(source));
    NIBBLER_VERIFY(waitFor([&finished] { return finished; }));
    NIBBLER_VERIFY(controller.installation().ready());
    NIBBLER_VERIFY(waitFor([&] { return controller.serverOptions().known; }));

    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::DoneStep);
    const auto answered = [&] { return !controller.memoryCheckRunning() && controller.memoryPlan().has_value(); };
    NIBBLER_VERIFY(waitFor(answered));
    page.activateLayout();
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model fits this PC's memory"), &page));
    NIBBLER_VERIFY(anyLabelStartsWith(&page, "It takes 30.0 GB of the GPU's 64.0 GB share", true));
    std::vector<CheckBox*> boxes;
    collect(static_cast<Widget*>(&page), boxes);
    CheckBox* loadNow = nullptr;
    for (CheckBox* box : boxes)
        if (box->text() == "Load the model now")
            loadNow = box;
    NIBBLER_VERIFY(loadNow && loadNow->isChecked());

    // The server's refusal for a 128 GB laptop with a 96 GB share.
    SetEnvironmentVariableW(
        L"FAKE_NIBBLER_PLAN",
        L"{\"format\":1,\"ok\":false,\"error\":\"not enough memory that the GPU can map for the model: it keeps "
        L"22.9 GiB in pinned Windows memory (20.3 GiB of tables, 2.4 GiB of conversation snapshots, 0.2 GiB of "
        L"buffers), but the GPU can map only 15.2 GiB of the 30.5 GiB that Windows has (shared GPU memory), 15.2 "
        L"GiB of it free. Give the GPU a smaller memory share so Windows keeps more of the RAM: NVIDIA app > "
        L"System > Advanced > GPU memory, at most 80 GB (about 62 % of the 128 GB of memory, where the slider "
        L"shows a percentage; Windows then has about 48 GB), then restart the computer. The slider's value and "
        L"the share Windows applies can differ: after the restart, Task Manager > Performance > GPU should show "
        L"at most 80 GB of dedicated GPU memory\"}");
    PushButton* again = button(&page, "Check again");
    NIBBLER_VERIFY(again && shown(again, &page));
    again->clicked.emit();
    NIBBLER_VERIFY(waitFor([&] { return answered() && !controller.memoryPlan()->ok; }));
    SetEnvironmentVariableW(L"FAKE_NIBBLER_PLAN", nullptr);
    page.activateLayout();
    NIBBLER_VERIFY(shown(labelSaying(&page, "The model won't load with this PC's memory as it is"), &page));
    NIBBLER_VERIFY(anyLabelStartsWith(&page, "Not enough memory that the GPU can map", true));
    NIBBLER_VERIFY(!loadNow->isChecked());
    // The setup's window (820 high under a 32 px title bar) holds it.
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32 - 80);
}

// The PC step with every check and the memory for Windows warning, as on
// the 128 GB laptop with a 96 GB share: the warning's fix in full, no info
// bar (the row says it), Next enabled, and the step within the setup's
// window; and with a check failed besides, that check's fix first.
NIBBLER_TEST_CASE(aWarningInThePcCheckLetsTheSetupGoOn)
{
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    settings.server()->setInstallFolder(dir.path() + "/Nibbler");
    ServerController controller(settings.server());
    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::PcStep);
    // What the check found, made up: the first check the page started is
    // left to run, and its answer would come later.
    const auto made = [](const char* id, const char* name, PcCheckItem::Status status, const std::string& value,
                         const std::string& fix = {}) {
        PcCheckItem item;
        item.id = id;
        item.name = name;
        item.status = status;
        item.value = value;
        item.fix = fix;
        return item;
    };
    using Status = PcCheckItem::Status;
    const MemoryFacts big { 128.0 * (1 << 30), 95.99 * (1 << 30), 30.5 * (1 << 30), 17.5 * (1 << 30),
                            15.25 * (1 << 30) };
    const PcCheckItem windows = ServerMemory::check(big);
    NIBBLER_COMPARE(static_cast<int>(windows.status), static_cast<int>(Status::Warning));
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    controller.setPcCheck({ made("arm64", "Windows on Arm", Status::Ok, "ARM64"),
                            made("gpu", "NVIDIA GPU", Status::Ok,
                                 "NVIDIA RTX Spark N1X (6144-core Blackwell RTX GPU), compute capability 12.1"),
                            made("driver", "NVIDIA driver", Status::Ok, "621.47 (needs 616.41 or newer)"),
                            made("memory", "Memory", Status::Ok, "128.0 GB installed (needs 120 GB)"),
                            made("gpuShare", "GPU memory share", Status::Ok, "96.0 GB (needs 32 GB; from DXGI)"),
                            windows,
                            made("vcRuntime", "Visual C++ runtime (ARM64)", Status::Ok,
                                 "14.52.37029 (needs 14.44 or newer)"),
                            made("disk", "Free disk space", Status::Ok, "1124.6 GB free on C:\\ (needs 50.0 GB)") });
    page.activateLayout();
    NIBBLER_VERIFY(shown(labelSaying(&page, windows.fix), &page));
    const auto shownBar = [&page]() -> const InfoBar* {
        std::vector<InfoBar*> bars;
        collect(static_cast<Widget*>(&page), bars);
        for (const InfoBar* bar : bars)
            if (shown(bar, &page))
                return bar;
        return nullptr;
    };
    NIBBLER_VERIFY(shownBar() == nullptr);
    PushButton* next = button(&page, "Next");
    NIBBLER_VERIFY(next && next->isEnabled());
    // The setup's window (820 high under a 32 px title bar) holds it.
    std::cout << "   PC step with the warning: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);

    // An old driver besides: its fix and the info bar, the warning's mark
    // without its advice (what blocks comes first), within the window.
    std::vector<PcCheckItem> items = controller.pcCheck();
    for (PcCheckItem& item : items)
        if (item.id == "driver")
            item = made("driver", "NVIDIA driver", Status::Failed, "610.10 (needs 616.41 or newer)",
                        "Update the NVIDIA driver to 616.41 or newer: NVIDIA app > Drivers, or "
                        "https://www.nvidia.com/drivers");
    controller.setPcCheck(items);
    page.activateLayout();
    NIBBLER_VERIFY(shownBar() != nullptr);
    NIBBLER_COMPARE(shownBar()->title(), std::string("This PC can't run the model yet"));
    NIBBLER_VERIFY(!next->isEnabled());
    NIBBLER_VERIFY(shown(labelSaying(&page, items[2].fix), &page));
    NIBBLER_VERIFY(!shown(labelSaying(&page, windows.fix), &page));
    std::cout << "   and a failure: " << page.heightForWidth(900) << " of " << 820 - 32 << " px\n";
    NIBBLER_VERIFY(page.heightForWidth(900) <= 820 - 32);
}

namespace {

// The stand-in server installed in `root` with the model's files in place
// (from an earlier installation), and its options read.
bool installStandIn(ServerController& controller, const std::string& root, const std::string& dir)
{
    Paths::makePath(root + "/bin");
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               copied);
    if (copied)
        return false;
    writeText(root + "/package.json", R"({"version": "0.4.3", "commit": "abc1234"})");
    writeManifest(root, Package::Current);
    const std::string source = dir + "/Earlier";
    writeText(source + "/model-00001-of-00004.safetensors", kNvidiaShard);
    writeText(source + "/model.safetensors", kDrafter);
    controller.reinspect();
    bool finished = false;
    ScopedConnection connection =
        controller.modelInstallFinished.connect([&](const ModelInstallResult&) { finished = true; });
    return controller.installModels(source) && waitFor([&finished] { return finished; })
        && controller.installation().ready() && waitFor([&] { return controller.serverOptions().known; });
}

// The PC check of a PC with 64 GB, made up: the memory's row warns.
std::vector<PcCheckItem> pcWith64Gb()
{
    const auto made = [](const char* id, const char* name, PcCheckItem::Status status, const std::string& value) {
        PcCheckItem item;
        item.id = id;
        item.name = name;
        item.status = status;
        item.value = value;
        return item;
    };
    using Status = PcCheckItem::Status;
    // This fork removed the memory-size checks: the memory row reports the
    // size as Ok, never a warning, so the 64 GB experimental path is gone.
    return { made("arm64", "Windows on Arm", Status::Ok, "ARM64"),
             made("memory", "Memory", Status::Ok, "64.0 GB installed"),
             made("gpuShare", "GPU memory share", Status::Ok, "48.0 GB (needs 32 GB; from DXGI)"),
             made("windowsMemory", "Memory for Windows", Status::Ok, "14.7 GB for Windows") };
}

} // namespace

// A PC with 64 GB: the setup saves the server's settings for it as soon
// as the server has said which options it takes, and its last step says
// so, with older servers' caveat and the pagefile advised; settings of the
// user's own are kept, and a check after that does not change them.
NIBBLER_TEST_CASE(aPcWith64GbGetsTheSettingsForItFromTheSetup)
{
    // This fork removed the memory-size checks: a 64 GB PC is no longer
    // special. The setup does not save the experimental 64 GB settings and
    // shows no "64 GB machine" line; the defaults stay.
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    ServerController controller(settings.server());
    NIBBLER_VERIFY(installStandIn(controller, root, dir.path()));
    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::PcStep);
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    // The defaults so far: this laptop has 128 GB.
    NIBBLER_COMPARE(controller.installation().settings.ctx, ServerSettings().ctx);

    controller.setPcCheck(pcWith64Gb());
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    // No 64 GB experimental settings saved: the settings stay the defaults.
    const ServerSettings saved = ServerInstallation::readSettings(ServerLayout(root));
    NIBBLER_COMPARE(saved.ctx, ServerSettings().ctx);
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(controller.pcCheck()));

    page.showStep(SetupPage::DoneStep);
    NIBBLER_VERIFY(waitFor([&] { return !controller.memoryCheckRunning() && controller.memoryPlan().has_value(); }));
    page.activateLayout();
    // No "64 GB machine" line any more.
    NIBBLER_VERIFY(!anyLabelStartsWith(&page, "64 GB machine", true));
}

// An older server (0.4.2: no --tables-gpu, no --snapshots, no dry run):
// what it takes of the settings for 64 GB is saved, and the last step
// names what it does not take.
NIBBLER_TEST_CASE(anOlderServerOnA64GbPcIsToldWhatItLacks)
{
    // This fork removed the memory-size checks: a 64 GB PC is no longer
    // special, so an older server is not told what the experimental 64 GB
    // settings lack -- those settings are never applied.
    TempDir dir("nibbler-setup");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    SetEnvironmentVariableW(L"FAKE_NIBBLER_HELP", L"0.4.2");
    ServerController controller(settings.server());
    const bool installed = installStandIn(controller, root, dir.path());
    SetEnvironmentVariableW(L"FAKE_NIBBLER_HELP", nullptr);
    NIBBLER_VERIFY(installed);
    NIBBLER_VERIFY(!controller.serverOptions().supports("--tables-gpu"));
    SetupPage page(&controller, settings.server(), nullptr);
    page.setGeometry(Rect(0, 0, 900, 680));
    page.showStep(SetupPage::PcStep);
    NIBBLER_VERIFY(waitFor([&] { return !controller.pcCheckRunning(); }));
    controller.setPcCheck(pcWith64Gb());
    NIBBLER_VERIFY(!controller.pcCheckRunning());
    // No experimental 64 GB settings saved: the settings stay the defaults.
    const ServerSettings saved = ServerInstallation::readSettings(ServerLayout(root));
    NIBBLER_COMPARE(saved.ctx, ServerSettings().ctx);
    NIBBLER_VERIFY(!saved.tablesGpu);
    NIBBLER_VERIFY(!PcCheck::sixtyFourGb(controller.pcCheck()));

    page.showStep(SetupPage::DoneStep);
    page.activateLayout();
    // No "does not take --tables-gpu" line: the 64 GB path is gone.
    NIBBLER_VERIFY(!anyLabelStartsWith(&page, "64 GB machine", true));
}

// ---------------------------------------------------------------------
// The Server card's Network part (the settings page has none)
// ---------------------------------------------------------------------

namespace {

// The Network part's header, its text boxes (port, API key, allowed host
// names, trusted web pages) and its switch (the local network).
struct NetworkPart {
    ExpanderHeader* head = nullptr;
    TextField* port = nullptr;
    TextField* apiKey = nullptr;
    TextField* hosts = nullptr;
    TextField* origins = nullptr;
    ToggleSwitch* lan = nullptr;
};

NetworkPart networkPart(Widget* page)
{
    NetworkPart part;
    Label* title = labelSaying(page, "Network");
    for (Widget* w = title; w && !part.head; w = w->parentWidget())
        part.head = dynamic_cast<ExpanderHeader*>(w);
    std::vector<TextField*> boxes;
    collect(page, boxes);
    if (boxes.size() == 4) {
        part.port = boxes[0];
        part.apiKey = boxes[1];
        part.hosts = boxes[2];
        part.origins = boxes[3];
    }
    // Between the App card's switch and the Setup card's.
    std::vector<ToggleSwitch*> toggles;
    collect(page, toggles);
    if (toggles.size() == 3)
        part.lan = toggles[1];
    return part;
}

void typeInto(TextField* box, const std::string& text)
{
    box->setText(text);
    box->textEdited.emit(text);
}

} // namespace

// Port, local network, API key, host names and web pages: under the
// Server card's closed Network header, as settings.json has them, checked
// as they are typed and saved with the part's own Save, the rest of the
// file left as it is.
NIBBLER_TEST_CASE(theNetworkIsTheServerCardsAndSavedFromThere)
{
    Fixture home(nullptr);
    const std::string root = home.dir.path() + "/Nibbler";
    writeText(root + "/settings.json",
              R"({"port": 9000, "listen": "0.0.0.0", "apiKey": "secret", "slots": 4, "mine": "kept"})");
    home.controller->reinspect();
    Widget* page = home.page.get();
    const NetworkPart net = networkPart(page);
    NIBBLER_VERIFY(net.head && net.port && net.apiKey && net.hosts && net.origins && net.lan);
    if (!net.head || !net.port || !net.lan)
        return;
    // Inside the Server card, after its rows; closed at first.
    std::vector<Widget*> all;
    collect(page, all);
    const auto at = [&all](const Widget* w) { return std::find(all.begin(), all.end(), w) - all.begin(); };
    NIBBLER_VERIFY(at(net.head) > at(labelSaying(page, "Server")));
    NIBBLER_VERIFY(at(net.head) < at(labelSaying(page, "Setup")));
    NIBBLER_VERIFY(!net.head->isOpen());
    NIBBLER_VERIFY(!shown(net.port, page));
    net.head->setOpen(true);
    NIBBLER_VERIFY(shown(net.port, page));

    // As the file has them; the key as a password.
    NIBBLER_COMPARE(net.port->text(), std::string("9000"));
    NIBBLER_COMPARE(net.apiKey->text(), std::string("secret"));
    NIBBLER_VERIFY(net.apiKey->isPassword());
    NIBBLER_VERIFY(net.lan->isOn());
    PushButton* save = button(page, "Save");
    PushButton* discard = button(page, "Discard changes");
    NIBBLER_VERIFY(save && discard);
    if (!save || !discard)
        return;
    NIBBLER_VERIFY(!save->isEnabled());
    NIBBLER_VERIFY(!discard->isEnabled());

    // What is wrong is said under the row's name, and not saved.
    typeInto(net.port, "70000");
    NIBBLER_VERIFY(labelSaying(page, "Enter a whole number from 1 to 65535.") != nullptr);
    NIBBLER_VERIFY(net.port->isInvalid());
    NIBBLER_VERIFY(!save->isEnabled());
    NIBBLER_VERIFY(discard->isEnabled());

    typeInto(net.port, "8086");
    NIBBLER_VERIFY(!net.port->isInvalid());
    NIBBLER_VERIFY(labelSaying(page, "Enter a whole number from 1 to 65535.") == nullptr);
    typeInto(net.hosts, "nibbler.local, my-pc");
    NIBBLER_VERIFY(save->isEnabled());
    save->clicked.emit();
    const ServerSettings saved = ServerInstallation::readSettings(ServerLayout(root));
    NIBBLER_COMPARE(saved.port, 8086);
    NIBBLER_COMPARE(saved.allowedHosts, (std::vector<std::string> { "nibbler.local", "my-pc" }));
    NIBBLER_COMPARE(saved.listen, std::string("0.0.0.0"));
    NIBBLER_COMPARE(saved.apiKey, std::string("secret"));
    // The rest of the file as it was.
    NIBBLER_COMPARE(saved.slots, 4);
    std::string file;
    NIBBLER_VERIFY(Paths::readFile(root + "/settings.json", &file));
    NIBBLER_VERIFY(file.find("\"mine\": \"kept\"") != std::string::npos);
    NIBBLER_VERIFY(labelSaying(page, "Saved.") != nullptr);
    NIBBLER_VERIFY(!save->isEnabled());
    NIBBLER_VERIFY(!discard->isEnabled());

    // Thrown away: back to the file's.
    typeInto(net.port, "1234");
    net.lan->setOn(false);
    NIBBLER_VERIFY(discard->isEnabled());
    discard->clicked.emit();
    NIBBLER_COMPARE(net.port->text(), std::string("8086"));
    NIBBLER_VERIFY(net.lan->isOn());
    NIBBLER_VERIFY(!save->isEnabled());
}

// The local network without a key: said under the key's row, and it can
// be saved so; a key typed takes the warning away.
NIBBLER_TEST_CASE(theNetworkWithoutAKeyIsSaidToBeOpen)
{
    Fixture home(nullptr);
    const std::string root = home.dir.path() + "/Nibbler";
    Widget* page = home.page.get();
    const NetworkPart net = networkPart(page);
    NIBBLER_VERIFY(net.lan && net.apiKey);
    if (!net.lan || !net.apiKey)
        return;
    const std::string open = "Without a key, anyone on your network can use the server.";
    NIBBLER_VERIFY(!net.lan->isOn());
    NIBBLER_VERIFY(labelSaying(page, open) == nullptr);
    net.lan->setOn(true);
    NIBBLER_VERIFY(labelSaying(page, open) != nullptr);
    PushButton* save = button(page, "Save");
    NIBBLER_VERIFY(save && save->isEnabled());
    typeInto(net.apiKey, "secret");
    NIBBLER_VERIFY(labelSaying(page, open) == nullptr);
    save->clicked.emit();
    const ServerSettings saved = ServerInstallation::readSettings(ServerLayout(root));
    NIBBLER_COMPARE(saved.listen, std::string("0.0.0.0"));
    NIBBLER_COMPARE(saved.apiKey, std::string("secret"));
}

// ---------------------------------------------------------------------
// The server's update from Home
// ---------------------------------------------------------------------

// "Update to <version>" on Home updates the server: it asks for the update
// itself, not for the setup's first step (where the user had to find the
// Server step and its button). The setup's Server step then starts the job
// at once; a loaded model is unloaded first. GitHub is a loopback server
// whose package is missing, so the job fails: the step says so, and Home is
// not brought back as after a good update.
NIBBLER_TEST_CASE(updateOnHomeUpdatesTheServerAndUnloadsTheModelFirst)
{
    TempDir dir("nibbler-update");
    SettingsManager settings(dir.path() + "/settings.db");
    const std::string root = dir.path() + "/Nibbler";
    settings.server()->setInstallFolder(root);
    Paths::makePath(root + "/bin");
    std::error_code copied;
    std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                               copied);
    NIBBLER_VERIFY(!copied);
    writeText(root + "/package.json", R"({"version": "0.4.3", "commit": "abc1234"})");
    writeText(root + "/settings.json", "{\"port\": " + std::to_string(freePort()) + "}");
    writeManifest(root, Package::Current);
    const std::string earlier = dir.path() + "/Earlier";
    writeText(earlier + "/model-00001-of-00004.safetensors", kNvidiaShard);
    writeText(earlier + "/model.safetensors", kDrafter);

    // The newest release on the loopback GitHub: 0.4.4, whose zip is not there.
    int downloads = 0;
    LoopbackHttpServer github([&downloads](const LoopbackHttpServer::Request& request) {
        LoopbackHttpServer::Reply reply;
        if (request.path.rfind("/download/", 0) == 0) {
            ++downloads;
            reply.status = 404;
            reply.body = "no such file";
            return reply;
        }
        reply.contentType = "application/json";
        return reply;
    });
    const std::string releaseJson
        = "{\"tag_name\":\"v0.4.4\",\"name\":\"Nibbler 0.4.4\",\"html_url\":\"https://github.com/HelgeMagnusKeck/"
          "Nibbler/releases/tag/v0.4.4\",\"published_at\":\"2026-12-19T13:58:11Z\",\"assets\":[{\"name\":"
          "\"Nibbler-0.4.4-win-arm64.zip\",\"size\":1000,\"browser_download_url\":\""
          + github.url("/download/Nibbler-0.4.4-win-arm64.zip") + "\",\"digest\":\"sha256:" + std::string(64, 'a')
          + "\"}]}";
    LoopbackHttpServer api([&releaseJson](const LoopbackHttpServer::Request&) {
        LoopbackHttpServer::Reply reply;
        reply.contentType = "application/json";
        reply.body = releaseJson;
        return reply;
    });

    ServerController controller(settings.server());
    StopAtEnd stopAtEnd { controller };
    int installs = 0;
    PackageResult installed;
    ScopedConnection installedConnection = controller.serverInstallFinished.connect([&](const PackageResult& r) {
        installed = r;
        ++installs;
    });
    int models = 0;
    ScopedConnection modelConnection = controller.modelInstallFinished.connect([&](const ModelInstallResult&) {
        ++models;
    });
    NIBBLER_VERIFY(controller.installModels(earlier));
    NIBBLER_VERIFY(waitFor([&models] { return models == 1; }));
    NIBBLER_VERIFY(controller.installation().ready());
    controller.setReleaseUrl(api.url("/latest"));
    controller.fetchRelease();
    NIBBLER_VERIFY(waitFor([&] { return !controller.releaseFetching(); }));
    NIBBLER_VERIFY(controller.updateAvailable());

    // Home: the button asks for the update, not for the setup.
    HomePage home(&controller, settings.server(), nullptr, nullptr);
    home.setGeometry(Rect(0, 0, 900, 900));
    home.activateLayout();
    int setupAsked = 0, updateAsked = 0;
    ScopedConnection setupConnection = home.setupRequested.connect([&setupAsked] { ++setupAsked; });
    ScopedConnection updateConnection = home.serverUpdateRequested.connect([&updateAsked] { ++updateAsked; });
    PushButton* update = button(&home, "Update to 0.4.4");
    NIBBLER_VERIFY(update && update->isEnabled());
    update->clicked.emit();
    NIBBLER_COMPARE(updateAsked, 1);
    NIBBLER_COMPARE(setupAsked, 0);

    // The model loaded: Home's info bar offers the update anyway, and says
    // the model is unloaded for it.
    controller.start();
    NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Running; }, 30));
    home.activateLayout();
    {
        std::vector<InfoBar*> bars;
        collect(static_cast<Widget*>(&home), bars);
        bool said = false;
        for (const InfoBar* bar : bars)
            said = said || (bar->message() == "Nibbler server 0.4.4 is out. The update unloads the model and loads "
                                               "it again."
                            && bar->action() == "Update");
        NIBBLER_VERIFY(said);
    }

    // The setup's Server step, the update started at once: the model is
    // unloaded first, then the package is fetched.
    SetupPage setup(&controller, settings.server(), nullptr);
    setup.setGeometry(Rect(0, 0, 900, 680));
    int updated = 0;
    ScopedConnection updatedConnection = setup.serverUpdated.connect([&updated](bool) { ++updated; });
    setup.updateServer();
    setup.activateLayout();
    NIBBLER_VERIFY(setup.currentStep() == SetupPage::ServerStep);
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopping);
    NIBBLER_VERIFY(shown(labelSaying(&setup, "Unloading the model for the update to 0.4.4"), &setup));
    NIBBLER_VERIFY(!button(&setup, "Next")->isEnabled());
    NIBBLER_VERIFY(waitFor([&installs] { return installs == 1; }, 30));
    NIBBLER_VERIFY(controller.status().state == ServerState::Stopped);
    NIBBLER_VERIFY(downloads >= 1);
    // It failed (no package): the step says so, and Home is not brought back.
    NIBBLER_VERIFY(!installed.ok && !installed.cancelled);
    setup.activateLayout();
    NIBBLER_COMPARE(updated, 0);
    NIBBLER_VERIFY(setup.currentStep() == SetupPage::ServerStep);
    NIBBLER_VERIFY(shownInfoBar(&setup) != nullptr);

    // With the model unloaded the job starts at once, and the Server step's
    // own Update button is there to try again.
    setup.updateServer();
    NIBBLER_VERIFY(controller.serverInstallRunning() || installs == 2);
    NIBBLER_VERIFY(waitFor([&installs] { return installs == 2; }, 30));
    NIBBLER_COMPARE(updated, 0);
    setup.activateLayout();
    PushButton* again = button(&setup, "Update");
    NIBBLER_VERIFY(again && shown(again, &setup) && again->isEnabled());
}

// The Server card's row of the conversation cache's counters: there while
// the server runs and reports them (servers after 0.4.6), not for an
// older one, gone once it stops.
NIBBLER_TEST_CASE(theServerCardShowsTheCacheCountsOfANewerServer)
{
    const auto setHelp = [](const char* value) {
        SetEnvironmentVariableW(L"FAKE_NIBBLER_HELP", value ? toWide(value).c_str() : nullptr);
    };
    for (const char* help : { static_cast<const char*>(nullptr), "0.4.6" }) {
        NIBBLER_DATA_ROW(help ? help : "newest");
        TempDir dir("nibbler-cache-row");
        SettingsManager settings(dir.path() + "/settings.db");
        const std::string root = dir.path() + "/Nibbler";
        settings.server()->setInstallFolder(root);
        Paths::makePath(root + "/bin");
        std::error_code copied;
        std::filesystem::copy_file(Paths::toFsPath(FAKE_NIBBLER_EXE), Paths::toFsPath(root + "/bin/nibbler.exe"),
                                   copied);
        NIBBLER_VERIFY(!copied);
        writeText(root + "/package.json", R"({"version": "0.4.7", "commit": "abc1234"})");
        writeText(root + "/settings.json", "{\"port\": " + std::to_string(freePort()) + "}");
        writeManifest(root, Package::Current);
        const std::string earlier = dir.path() + "/Earlier";
        writeText(earlier + "/model-00001-of-00004.safetensors", kNvidiaShard);
        writeText(earlier + "/model.safetensors", kDrafter);
        setHelp(help);

        ServerController controller(settings.server());
        StopAtEnd stopAtEnd { controller };
        int models = 0;
        ScopedConnection modelConnection = controller.modelInstallFinished.connect(
            [&](const ModelInstallResult&) { ++models; });
        NIBBLER_VERIFY(controller.installModels(earlier));
        NIBBLER_VERIFY(waitFor([&models] { return models == 1; }));

        HomePage home(&controller, settings.server(), nullptr, nullptr);
        home.setGeometry(Rect(0, 0, 900, 900));
        home.activateLayout();
        auto* header = static_cast<ExpanderHeader*>(serverHeader(&home));
        Label* name = labelSaying(&home, "Conversation cache");
        NIBBLER_VERIFY(header && name);
        auto* part = static_cast<CardPart*>(name->parentWidget()->parentWidget());
        std::vector<Label*> labels;
        collect(static_cast<Widget*>(part), labels);
        NIBBLER_COMPARE(labels.size(), size_t(2));
        Label* line = labels[1];
        // Stopped: left out.
        NIBBLER_VERIFY(header->leavesOut(part));

        controller.start();
        NIBBLER_VERIFY(waitFor([&] { return controller.status().state == ServerState::Running; }, 30));
        // A poll or two of /metrics.
        NIBBLER_VERIFY(waitFor([&] { return controller.stats().reachable; }, 15));
        if (help) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            MainThread::drain();
            NIBBLER_VERIFY(!controller.stats().cache.has_value());
            NIBBLER_VERIFY(header->leavesOut(part));
        } else {
            NIBBLER_VERIFY(waitFor([&] { return controller.stats().cache.has_value(); }, 15));
            NIBBLER_VERIFY(!header->leavesOut(part));
            NIBBLER_COMPARE(line->text(), DisplayText::cacheCounts(*controller.stats().cache));
            NIBBLER_VERIFY(line->text().rfind("No requests yet", 0) == 0);
        }

        controller.stop();
        NIBBLER_VERIFY(waitFor([&] { return !controller.serverActive(); }, 30));
        MainThread::drain();
        NIBBLER_VERIFY(header->leavesOut(part));
        setHelp(nullptr);
    }
}
