// The base of every CoffeeOS application: a menu bar, toolbars, a body and a status bar, and
// the bookkeeping of a document that may have unsaved changes.
#pragma once

#include "core/files.h"
#include "core/settings.h"
#include "kit/dialogs.h"
#include "kit/icons.h"
#include "kit/widgets.h"

#include <memory>

Settings& settings();  // this process's copy

class AppWindow : public kit::Window {
public:
    AppWindow(std::string appName, const kit::Icon& icon, kit::Size size);

    // Another process changed the settings.
    virtual void settingsChanged() {}

protected:
    kit::MenuBar& menus() { return *menuBar_; }
    void addToolBar(kit::Component* bar);
    template <class T>
    T* setBody(T* body) {
        body_->removeAll();
        return body_->add(body);
    }
    void status(const std::string& message);
    void addStatusCell(kit::Component* cell);
    kit::Menu menu(std::initializer_list<kit::MenuItem> items) { return items; }

    // ---- the document
    const std::string& documentPath() const { return path_; }
    void setDocumentPath(const std::string& path);
    bool dirty() const { return dirty_; }
    void setDirty(bool dirty);
    bool confirmClose();                          // asks about unsaved work; false to stay open
    virtual bool saveDocument() { return true; }  // true when it is safely on disk
    virtual std::string closeQuestion() const;
    void error(const std::string& message);

    void closeRequested() override;
    void unhandledKey(kit::KeyEvent& e) override;

private:
    void updateTitle();
    std::string appName_, path_;
    bool dirty_ = false;
    kit::MenuBar* menuBar_;
    kit::Component *toolbars_, *body_, *cells_;
    kit::Label* status_;
};

inline kit::MenuItem item(std::string text, std::function<void()> action, std::string accelerator = "", bool enabled = true) {
    kit::MenuItem m;
    m.text = std::move(text);
    m.action = std::move(action);
    m.accelerator = std::move(accelerator);
    m.enabled = enabled;
    return m;
}

