#include "screens/screens.hpp"
#include "screens/widgets.hpp"
#include "screens/game_library.hpp"
#include "screens/homebrew.hpp"

#include <algorithm>

#include <memory>
#include <string>
#include <vector>

#include "app/updater.hpp"
#include "core/i18n.hpp"
#include "core/tasks.hpp"
#include "core/util.hpp"
#include "gfx/text.hpp"
#include "platform/platform.hpp"
#include "ui/ui.hpp"

namespace screens {
namespace {
using namespace ui;

#ifdef __WIIU__
using game_library::Game;

class GamesScreen : public app::Screen {
public:
    app::Section section() const override { return app::SEC_GAMES; }
    void on_enter() override { if (!loading_) Refresh(false); }
    void frame() override {
        const float x = content_x();
        const Id base = id("games-library");
        page_.begin(id(base, "page"));
        float y = page_.y(49);
        section_title(x, y, tr("Games"), tr("Your installed Wii U and Wii Virtual Console games"));
        y += 104;
        Id controls = id(base, "filters");
        if (chip(id(controls, "all"), Rect(x, y, 115, 42), tr("All games"), filter_ == 0, controls)) filter_ = 0;
        if (chip(id(controls, "mmc"), Rect(x + 128, y, 141, 42), tr("Internal"), filter_ == 1, controls, ic::STORAGE)) filter_ = 1;
        if (chip(id(controls, "usb"), Rect(x + 283, y, 120, 42), "USB", filter_ == 2, controls, ic::USB)) filter_ = 2;
        if (chip(id(controls, "homebrew"), Rect(x + 416, y, 175, 42), tr("Homebrew"), filter_ == 3, controls)) filter_ = 3;
        if (button(id(controls, "refresh"), Rect(W - 210, y, 144, 42), tr("Refresh"), ic::REFRESH, BTN_GHOST, controls)) Refresh(true);
        if (input().pressed_(BTN_Y) && !menu_active()) { input().eat(BTN_Y); Refresh(true); }
        if (loading_ && !games_.empty()) {
            const std::string checking = util::fmt(tr("%d titles checked"), progress_->checked.load());
            text::draw(font::caption, W - 210, y + 49, checking, theme().text2);
        }
        y += 79;

        std::vector<const Game*> visible;
        for (const Game& game : games_) {
            if (filter_ == 0 || (filter_ == 1 && !game.usb) || (filter_ == 2 && game.usb)) visible.push_back(&game);
        }
        if (filter_ == 0 || filter_ == 3) {
            for (const Game& game : homebrew_) visible.push_back(&game);
        }
        if (filter_ == 0) {
            std::stable_sort(visible.begin(), visible.end(), [](const Game* a, const Game* b) { return a->name < b->name; });
        }
        if (loading_ && visible.empty()) {
            const char* label = progress_->phase.load() == 2 ? tr("Scanning USB games") : tr("Scanning internal games");
            loading_indicator(x + (W - x - 64) * 0.5f, y + 85, label);
            const std::string checked = util::fmt(tr("%d titles checked"), progress_->checked.load());
            text::draw(font::caption, x + (W - x - 64) * 0.5f, y + 147, checked, theme().text2, text::CENTER);
            GridSpec placeholders;
            placeholders.cols = 5;
            placeholders.item_w = 186;
            placeholders.gap_x = 24;
            placeholders.shape = CARD_SQUARE;
            placeholders.loading = true;
            y += 195 + grid(id(base, "loading-tiles"), x, y + 195, placeholders, &page_);
        } else if (visible.empty()) {
            empty_state(Rect(x, y, W - x - 64, 320), ic::GAMEPAD,
                        failed_ ? tr("Could not read games") : tr("No installed games found"),
                        failed_ ? tr("Press Y to retry reading the Wii U library.") : tr("Choose another storage device or refresh the library."));
            y += 340;
        } else {
            GridSpec gridSpec;
            gridSpec.count = static_cast<int>(visible.size());
            gridSpec.cols = 5;
            gridSpec.item_w = 186;
            gridSpec.gap_x = 24;
            gridSpec.shape = CARD_SQUARE;
            gridSpec.item = [this, &visible](int i) {
                const Game& game = *visible[i];
                CardInfo card;
                card.image = game.icon;
                card.title = game.name;
                card.subtitle = !game.file.empty() ? "SD" : game.usb ? tr("USB storage") : tr("Internal memory");
                card.tag = !game.file.empty() ? "Homebrew" : game.wii ? "Wii VC" : "Wii U";
                card.icon = ic::GAMEPAD;
                return card;
            };
            gridSpec.on_click = [this, &visible](int i) { Open(*visible[i]); };
            y += grid(id(base, "tiles"), x, y, gridSpec, &page_);
        }
        page_.end(y + page_.scroll() + 10);
        hint_bar({{"A", tr("Launch")}, {"Y", tr("Refresh")}, {"B", tr("Back")}});
    }
private:
    struct Scan {
        game_library::Result library;
        std::vector<Game> homebrew;
    };
    void Refresh(bool full) {
        if (loading_) return;
        if (!loaded_) { games_ = game_library::cached(); loaded_ = true; }
        scope_.reset();
        progress_ = std::make_shared<game_library::Progress>();
        loading_ = true;
        failed_ = false;
        auto progress = progress_;
        scope_.run<Scan>([progress, full] {
                Scan scan;
                scan.library = game_library::scan(progress, full);
                scan.homebrew = homebrew::scan("/vol/external01", platform::data_dir() + "/homebrew-icons", platform::app_bundle());
                return scan;
            },
            [this](Scan scan) {
                game_library::Result& result = scan.library;
                games_ = std::move(result.games);
                homebrew_ = std::move(scan.homebrew);
                failed_ = result.failed;
                loaded_ = true;
                loading_ = false;
            });
    }
    void Open(const Game& game) {
        if (!game.file.empty()) {
            std::vector<MenuItem> choices;
            choices.push_back({tr("Start"), ic::GAMEPAD, [game] { game_library::launch(game, 1); }});
            show_menu(game.name, game.file, std::move(choices));
            return;
        }
        if (!game.wii) {
            std::vector<MenuItem> choices;
            choices.push_back({tr("Start game"), ic::GAMEPAD, [game] { game_library::launch(game, 1); }});
            show_menu(game.name, game.usb ? tr("Installed on USB") : tr("Installed on internal memory"), std::move(choices));
            return;
        }
        std::vector<MenuItem> choices;
        if (game.gamepad) choices.push_back({tr("Use GamePad as controller"), ic::GAMEPAD, [game] { game_library::launch(game, 0); }});
        choices.push_back({tr("TV only"), ic::TV, [game] { game_library::launch(game, 1); }});
        choices.push_back({tr("TV and GamePad screen"), ic::GAMEPAD, [game] { game_library::launch(game, 2); }});
        choices.push_back({tr("GamePad screen only"), ic::GAMEPAD, [game] { game_library::launch(game, 3); }});
        // For trying how a Wii VC game is best asked for (developer updates only).
        if (updater::dev_unlocked())
            choices.push_back({"TV only, by its path (a test)", ic::TV, [game] { game_library::launch(game, 1, true); }});
        show_menu(game.name, tr("Wii VC - choose your play mode"), std::move(choices));
    }
    bool loaded_ = false;
    bool loading_ = false;
    bool failed_ = false;
    int filter_ = 0;
    Page page_;
    tasks::Scope scope_;
    std::shared_ptr<game_library::Progress> progress_ = std::make_shared<game_library::Progress>();
    std::vector<Game> games_;
    std::vector<Game> homebrew_;
};
#else
class GamesScreen : public app::Screen {
public:
    app::Section section() const override { return app::SEC_GAMES; }
    void frame() override {
        empty_state(Rect(content_x(), 200, W - content_x() - 60, 320), ic::GAMEPAD,
                    tr("Wii U games"), tr("The games library is available on Wii U."));
    }
};
#endif
}
std::unique_ptr<app::Screen> make_games() { return std::make_unique<GamesScreen>(); }
}
