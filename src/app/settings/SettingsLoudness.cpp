// Settings > Audio > Loudness: the scan of the music library. The title, how far it has got
// ("1,240 of 3,880 songs measured") and the one button that fits: "Measure", then "Stop".
#include "app/I18n.h"
#include "app/LoudnessScan.h"
#include "app/settings/SettingsUi.h"
#include "ui/Controls.h"

namespace app::sui {

using namespace ui;
using settings::Item;

namespace {

class LoudnessScanRow : public Widget {
public:
    explicit LoudnessScanRow(const Item& item) {
        dir = Dir::Row;
        align = Align::Center;
        width = Length::Grow();
        pad = {0, kRowPad, 0, kRowPad};
        gap = 16;
        id = item.key;
        auto* text = Add<Widget>();
        text->dir = Dir::Column;
        text->width = Length::Grow();
        text->gap = 2;
        text->Add<Label>(item.Label(Lang()), TextStyle::Body, Tone::Primary);
        status_ = text->Add<Label>(L"", TextStyle::Small, Tone::Tertiary);
        status_->wrap = true;
        status_->width = Length::Grow();
        button_ = Add<Button>(L"", ButtonKind::Secondary);
        button_->minW = kSmallButtonW;
        button_->onClick = [] {
            LoudnessScan& scan = LoudnessScan::Get();
            if (scan.Running())
                scan.Stop();
            else
                scan.Start();
        };
        conn_ = Connect(LoudnessScan::Get().changed, [this] { Refresh(); });
        Refresh();
    }

private:
    void Refresh() {
        LoudnessScan& scan = LoudnessScan::Get();
        status_->SetText(scan.StatusText());
        button_->SetText(scan.Running() ? Tr(L"Stop") : Tr(L"Measure"));
        button_->id = scan.Running() ? "loudness-scan-stop" : "loudness-scan-start";
        button_->enabled = !scan.Stopping();  // for the fraction of a second the thread takes to end
        button_->helpText = status_->Text();
        InvalidateLayout();
    }

    Label* status_ = nullptr;
    Button* button_ = nullptr;
    ScopedConnection conn_;
};

}  // namespace

std::unique_ptr<Widget> MakeLoudnessScan(const Item& item) {
    return std::make_unique<LoudnessScanRow>(item);
}

}  // namespace app::sui
