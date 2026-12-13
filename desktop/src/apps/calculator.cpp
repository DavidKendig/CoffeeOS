// Calculator: four functions, memory keys, and an LCD.
#include "apps/apps.h"

#include "kit/x11.h"

#include <cmath>
#include <cstdio>

using namespace kit;

namespace {

// Up to ten decimals, grouped in thousands: 1,234.5
std::string formatted(double value) {
    char text[64];
    std::snprintf(text, sizeof text, "%.10f", value);
    std::string s = text;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    if (s == "-0") s = "0";
    const std::size_t first = s[0] == '-' ? 1 : 0;
    for (std::size_t i = std::min(s.find('.'), s.size()); i > first + 3;) s.insert(i -= 3, ",");
    return s;
}

class Keypad : public Component {
public:
    std::function<void(KeyEvent&)> onKey;
    Keypad() { focusable = true; }
    void keyPressed(KeyEvent& e) override { onKey(e); }
};

class CalculatorApp : public AppWindow {
public:
    CalculatorApp() : AppWindow("Calculator", icons::calculator(16), {268, 300}) {
        setResizable(false);
        const Color ink(0x1A2E1A), glass(0xCCE4B8);
        auto* page = setBody(new Keypad());
        page->setLayout(borderLayout(4, 4));
        page->border = emptyBorder(6, 6, 2, 6);
        page->onKey = [this](KeyEvent& e) { typed(e); };

        auto* lcd = page->add(new Component(), NORTH);
        lcd->setLayout(borderLayout());
        lcd->border = compound(loweredBevel(), emptyBorder(2, 2, 2, 2));
        lcd->background = glass;
        flags_ = lcd->add(new Label(" ", Font{"Dialog", BOLD, 10}), NORTH);
        flags_->setColor(ink);
        flags_->border = emptyBorder(2, 8, 0, 8);
        screen_ = lcd->add(new Label("0", Font{"Monospaced", BOLD, 22}, Align::Right));
        screen_->setColor(ink);
        screen_->border = emptyBorder(4, 8, 4, 8);

        auto* keys = page->add(new Component());
        keys->setLayout(gridLayout(5, 5, 3, 3));
        keys->border = emptyBorder(6, 6, 6, 6);
        for (const char* key : {"MC", "MR", "M+", "C", "CE", "7", "8", "9", "/", "sqrt", "4", "5", "6", "*", "%", "1", "2",
                                "3", "-", "1/x", "0", ".", "+/-", "+", "="}) {
            const std::string k = key;
            auto* b = keys->add(new Button(k, [this, k] { press(k); }));
            b->focusable = false;
            b->font = {"Dialog", BOLD, k.size() > 2 ? 10 : 13};
            b->margin = {1, 1, 1, 1};
            b->setPreferredSize({40, 30});
            const bool digit = k.find_first_not_of("0123456789.") == std::string::npos;
            b->color = digit ? Color(0x1F3A6E) : k == "=" ? darker(icons::GREEN, 0.1) : k[0] == 'M' ? Color(0x7A4A1F) : Color(0x8C2A22);
        }
        setFocus(page);
        status("Ready");
    }

private:
    void typed(KeyEvent& e) {
        const std::string t = e.text;
        e.consumed = true;
        if (e.sym == XK_Return || e.sym == XK_KP_Enter || t == "=") press("=");
        else if (e.sym == XK_BackSpace) press("CE");
        else if (e.sym == XK_Escape) press("C");
        else if (t.size() == 1 && std::string("0123456789.+-*/%").find(t) != std::string::npos && !(e.mods & (CTRL | ALT))) press(t);
        else e.consumed = false;
    }

    void press(const std::string& key) {
        if (key == "C") {
            accumulator_ = 0;
            pending_.clear();
            display(0);
            status("Cleared");
        } else if (key == "CE") {
            display(0);
        } else if (key == "MC") {
            memory_ = 0;
            flags_->setText(" ");
        } else if (key == "MR") {
            display(memory_);
        } else if (key == "M+") {
            memory_ += value();
            flags_->setText("M");
            fresh_ = true;
        } else if (key == "+/-") {
            display(-value());
        } else if (key == "sqrt") {
            if (value() < 0) fail("Invalid input");
            else display(std::sqrt(value()));
        } else if (key == "1/x") {
            if (value() == 0) fail("Cannot divide by zero");
            else display(1 / value());
        } else if (key == "%") {
            display(accumulator_ * value() / 100);
        } else if (key == "=") {
            equals();
        } else if (std::string("+-*/").find(key) != std::string::npos) {
            // Pressing a second operator changes the first instead of applying it.
            if (!fresh_ || pending_.empty()) equals();
            pending_ = key;
            accumulator_ = value();
            fresh_ = true;
            status(formatted(accumulator_) + " " + key);
        } else if (key == ".") {
            if (fresh_) screen_->setText("0.");
            else if (screen_->text().find('.') == std::string::npos) screen_->setText(screen_->text() + ".");
            fresh_ = false;
        } else {
            const bool start = fresh_ || screen_->text() == "0";
            if (start || screen_->text().size() < 14) screen_->setText(start ? key : screen_->text() + key);
            fresh_ = false;
        }
    }

    void equals() {
        if (!pending_.empty()) {
            const double right = value();
            const double result = pending_ == "+"   ? accumulator_ + right
                                  : pending_ == "-" ? accumulator_ - right
                                  : pending_ == "*" ? accumulator_ * right
                                                    : accumulator_ / right;
            if (!std::isfinite(result)) {
                fail("Cannot divide by zero");
                accumulator_ = 0;
            } else {
                display(result);
                status(" ");
            }
            pending_.clear();
        }
        fresh_ = true;
    }

    double value() const {
        std::string digits;
        for (const char c : screen_->text())
            if (c != ',') digits += c;
        double v = 0;
        return std::sscanf(digits.c_str(), "%lf", &v) == 1 ? v : 0;
    }
    void display(double v) {
        screen_->setText(formatted(v));
        fresh_ = true;
    }
    void fail(const std::string& message) {
        screen_->setText("E");
        status(message);
        fresh_ = true;
    }

    Label *screen_, *flags_;
    double accumulator_ = 0, memory_ = 0;
    std::string pending_;
    bool fresh_ = true;  // the next digit starts a new number
};

}  // namespace

std::unique_ptr<AppWindow> makeCalculator() { return std::make_unique<CalculatorApp>(); }
