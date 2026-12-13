// Media Player: a playlist, a lit display and a live meter. Plays PCM and MIDI itself.
#include "apps/apps.h"
#include "media/media.h"
#include "shell/programs.h"

#include <cstdio>

using namespace kit;

namespace {

constexpr int SEEK_STEPS = 1000;

class Display : public Component {
public:
    Display() {
        setPreferredSize({400, 200});
        border = compound(loweredBevel(), emptyBorder(1, 1, 1, 1));
    }
    void show(const std::string& title, const std::string& subtitle, bool warning) {
        title_ = title;
        subtitle_ = subtitle;
        warning_ = warning;
        position = 0;
        duration = -1;
        repaint();
    }
    void attach(media::Levels* levels) {
        levels_ = levels;
        bars_.assign(levels ? static_cast<std::size_t>(levels->channels()) : 0, 0.f);
        repaint();
    }
    void paint(Graphics& g) override {
        const int w = width(), h = height();
        g.vGradient(0, 0, w, h, lighter(SCREEN, 0.08), SCREEN);
        g.setFont({"Dialog", BOLD, 14});
        g.setColor(warning_ ? WARN : LCD);
        g.drawString(elide(g.font(), title_, w - 24), 12, 26);
        g.setFont({"Dialog", PLAIN, 11});
        g.setColor(LCD_DIM);
        g.drawString(elide(g.font(), subtitle_, w - 24), 12, 44);

        g.setFont({"Monospaced", BOLD, 28});
        g.setColor(LCD);
        const std::string now = clock(position), of = "of " + (duration > 0 ? clock(duration) : "--:--");
        g.drawString(now, w - textWidth(g.font(), now) - 14, 88);
        g.setFont(MONO_FONT);
        g.setColor(LCD_DIM);
        g.drawString(of, w - textWidth(g.font(), of) - 14, 106);
        meter(g, w, h);
    }
    std::int64_t position = 0, duration = -1;

private:
    static constexpr Color SCREEN{0x101814}, LCD{0x6CE886}, LCD_DIM{0x397A4A}, WARN{0xE8C46A};

    static std::string clock(std::int64_t micros) {
        const int s = static_cast<int>(std::max<std::int64_t>(0, micros) / 1000000);
        char text[32];
        std::snprintf(text, sizeof text, "%d:%02d", s / 60, s % 60);
        return text;
    }

    void meter(Graphics& g, int w, int h) {
        const int n = static_cast<int>(bars_.size()), top = 124, bottom = h - 14, tall = bottom - top;
        if (!levels_ || n == 0 || tall < 20) return;
        const auto fresh = levels_->read(0.06f);
        const int gap = n > 8 ? 2 : 6, wide = std::max(3, (w - 24 - gap * (n - 1)) / n);
        int x = 12;
        for (std::size_t i = 0; i < bars_.size(); i++) {
            bars_[i] = std::max(i < fresh.size() ? fresh[i] : 0.f, bars_[i] - 0.05f);
            g.setColor(mix(SCREEN, LCD, 0.12));
            g.fillRect(x, top, wide, tall);
            const int lit = static_cast<int>(bars_[i] * static_cast<float>(tall));
            for (int up = 4; up < lit; up += 5) {
                g.setColor(up > tall * 0.85 ? Color(0xE05A3C) : up > tall * 0.6 ? WARN : LCD);
                g.fillRect(x + 1, bottom - up, wide - 2, 3);
            }
            x += wide + gap;
        }
    }

    std::string title_ = "No media loaded", subtitle_ = "Open a file to begin";
    bool warning_ = false;
    media::Levels* levels_ = nullptr;
    std::vector<float> bars_;
};

class MediaPlayerApp : public AppWindow {
public:
    explicit MediaPlayerApp(const std::string& file)
        : AppWindow("Media Player", icons::media(16), {700, 460}), tick_(50, [this] { tick(); }) {
        auto* page = setBody(new Component());
        page->setLayout(borderLayout(4, 0));
        auto* left = page->add(new Component());
        left->setLayout(borderLayout(0, 3));
        left->border = emptyBorder(4, 4, 4, 4);
        display_ = left->add(new Display());
        seek_ = left->add(new Slider(SEEK_STEPS, 0, [this](int v, bool dragging) {
            seeking_ = dragging;
            if (!dragging && player_ && player_->duration() > 0) player_->seek(player_->duration() * v / SEEK_STEPS);
        }), SOUTH);
        list_ = new ListView();
        list_->onOpen = [this](int i) { open(queue_[static_cast<std::size_t>(i)]); };
        auto* box = page->add(new Component(), EAST);
        box->setLayout(borderLayout());
        box->border = titledBorder("Playlist");
        box->setPreferredSize({210, 100});
        box->add(new ScrollPane(list_, false));

        auto* bar = new ToolBar();
        bar->add(toolButton(icons::folderOpen(20), "Open...", [this] { openFileDialog(); }));
        bar->gap();
        previous_ = bar->add(toolButton(icons::mediaPrevious(20), "Previous", [this] { step(-1); }));
        play_ = bar->add(toolButton(icons::mediaPlay(20), "Play", [this] { playOrPause(); }));
        stop_ = bar->add(toolButton(icons::mediaStop(20), "Stop", [this] { stop(); }));
        next_ = bar->add(toolButton(icons::mediaNext(20), "Next", [this] { step(1); }));
        bar->gap();
        bar->add(new Label(" Volume "));
        volume_ = bar->add(new Slider(100, 80, [this](int v, bool) {
            if (player_) player_->setVolume(static_cast<float>(v) / 100);
        }));
        volume_->setPreferredSize({90, 22});
        volume_->tooltip = "Volume";
        bar->gap();
        bar->add(toolButton(icons::mediaHandover(20), "Open in VLC", [this] { openInVlc(); }));
        addToolBar(bar);
        buildMenus();

        seek_->setEnabled(false);
        if (!file.empty()) {
            addFolder(files::parent(file));
            open(file);
        } else {
            addFolder(files::home() + "/Music");
            status(queue_.empty() ? "Playlist empty. Open a file to begin."
                                  : std::to_string(queue_.size()) + " item(s) in " + files::home() + "/Music.");
        }
        tick_.start();
    }

private:
    void buildMenus() {
        menus().addMenu("File", [this] {
            return Menu{item("Open...", [this] { openFileDialog(); }, "Ctrl+O"),
                        item("Add Folder...", [this] { addFolderDialog(); }),
                        separator(),
                        item("Open in VLC", [this] { openInVlc(); }),
                        item("Send Playlist to VLC", [this] { sendToVlc(queue_); }),
                        separator(),
                        item("Close", [this] { closed = true; }, "Ctrl+W")};
        });
        menus().addMenu("Playback", [this] {
            const bool playing = player_ && player_->isPlaying();
            return Menu{item(playing ? "Pause" : "Play", [this] { playOrPause(); }, "Ctrl+P", play_->enabled()),
                        item("Stop", [this] { stop(); }, "", stop_->enabled()), separator(),
                        item("Previous", [this] { step(-1); }), item("Next", [this] { step(1); })};
        });
        menus().addMenu("Playlist", [this] {
            return Menu{item("Remove Selected", [this] { removeSelected(); }, "Delete", list_->selected() >= 0),
                        item("Clear", [this] { clear(); })};
        });
        menus().addMenu("Help", [this] {
            return Menu{item("Which Formats?", [this] {
                tell(this, "Media Player",
                     "CoffeeOS plays, on its own:\n\n  WAV, AU, AIFF    uncompressed sound\n"
                     "  MID, RMI, KAR    music, through its own synthesiser\n\n"
                     "Everything else on the playlist -- MP3, MP4, MKV, FLAC and the rest -- needs codecs, and is "
                     "handed to VLC when you have installed it (sudo xbps-install vlc).");
            })};
        });
    }

    void openFileDialog() {
        if (const auto path = openFile(this, "Open Media", files::home() + "/Music", media::allExtensions())) open(*path);
    }
    void addFolderDialog() {
        const auto folder = chooseFolder(this, "Add Folder", files::home());
        if (!folder) return;
        const std::size_t before = queue_.size();
        addFolder(*folder);
        status("Added " + std::to_string(queue_.size() - before) + " item(s) from " + *folder + ".");
    }
    void add(const std::string& path) {
        if (std::find(queue_.begin(), queue_.end(), path) == queue_.end()) queue_.push_back(path);
    }
    void addFolder(const std::string& folder) {
        for (const std::string& path : files::list(folder))
            if (!files::isDirectory(path) && media::isMedia(path)) add(path);
        showQueue();
    }
    void showQueue() {
        std::vector<ListItem> items;
        for (const std::string& path : queue_) {
            const bool ours = media::isPlayable(path);
            items.push_back({files::name(path), ours ? icons::media(16) : icons::mediaHandover(16),
                             media::label(path) + (ours ? " -- played by CoffeeOS" : " -- needs VLC")});
        }
        list_->setItems(std::move(items));
        const auto at = std::find(queue_.begin(), queue_.end(), loaded_);
        if (at != queue_.end()) list_->select(static_cast<int>(at - queue_.begin()), false);
        refresh();
    }

    void open(const std::string& path) {
        release();
        loaded_ = path;
        add(path);
        showQueue();
        const std::string name = files::name(path);
        setTitle(name + " - Media Player");
        seek_->setValue(0);
        if (!media::isPlayable(path)) {
            const bool known = media::isMedia(path);
            const std::string label = media::label(path);
            display_->show(name, known ? label + " -- needs VLC to decode" : "not a media file", true);
            status(!known ? name + " is not a media file."
                          : label + " is a format CoffeeOS cannot decode. " +
                                (hasCommand("vlc") ? "Use Open in VLC." : "Install VLC to play it."));
            return;
        }
        try {
            player_ = media::openPlayer(path);
        } catch (const std::runtime_error& e) {
            display_->show(name, "could not be opened", true);
            status("Could not open " + name + ".");
            error("Could not open " + name + ":\n\n" + e.what());
            return;
        }
        player_->setVolume(static_cast<float>(volume_->value()) / 100);
        display_->show(name, player_->describe(), false);
        display_->attach(&player_->levels());
        seek_->setEnabled(player_->duration() > 0);
        status(player_->describe());
        player_->play();
        refresh();
    }

    void playOrPause() {
        if (!player_) {
            if (!queue_.empty()) open(queue_[static_cast<std::size_t>(std::max(0, list_->selected()))]);
            return;
        }
        if (player_->isPlaying()) {
            player_->pause();
            status("Paused.");
        } else {
            player_->play();
            status("Playing " + files::name(loaded_) + ".");
        }
        refresh();
    }
    void stop() {
        if (player_) {
            player_->stop();
            seek_->setValue(0);
            status("Stopped.");
        }
        refresh();
    }
    void step(int by) {
        const auto at = std::find(queue_.begin(), queue_.end(), loaded_);
        const int next = at == queue_.end() ? 0 : static_cast<int>(at - queue_.begin()) + by;
        if (next < 0 || next >= static_cast<int>(queue_.size())) status(by < 0 ? "Start of playlist." : "End of playlist.");
        else open(std::string(queue_[static_cast<std::size_t>(next)]));
    }
    void removeSelected() {
        const int i = list_->selected();
        if (i < 0) return;
        if (queue_[static_cast<std::size_t>(i)] == loaded_) unload();
        queue_.erase(queue_.begin() + i);
        showQueue();
    }
    void clear() {
        unload();
        queue_.clear();
        showQueue();
        status("Playlist cleared.");
    }
    void unload() {
        release();
        loaded_.clear();
        seek_->setValue(0);
        display_->show("No media loaded", "Open a file to begin", false);
        setTitle("Media Player");
    }

    void openInVlc() {
        const int i = list_->selected();
        if (i >= 0) sendToVlc({queue_[static_cast<std::size_t>(i)]});
        else status("Nothing selected.");
    }
    void sendToVlc(std::vector<std::string> paths) {
        if (paths.empty()) {
            status("Playlist empty.");
        } else if (!hasCommand("vlc")) {
            error("VLC is not installed.\n\nInstall it with: sudo xbps-install vlc");
        } else {
            status("Handed " + std::to_string(paths.size()) + " item(s) to VLC.");
            paths.insert(paths.begin(), "vlc");
            spawn(paths);
        }
    }

    void tick() {
        if (!player_) return;
        if (player_->takeFinished()) {
            const auto at = std::find(queue_.begin(), queue_.end(), loaded_);
            if (at != queue_.end() && at + 1 != queue_.end()) return open(std::string(*(at + 1)));
            stop();
            status("End of playlist.");
        }
        display_->position = player_->position();
        display_->duration = player_->duration();
        display_->repaint();
        if (!seeking_ && player_->duration() > 0)
            seek_->setValue(static_cast<int>(player_->position() * SEEK_STEPS / player_->duration()));
    }

    void refresh() {
        const bool playing = player_ && player_->isPlaying();
        play_->icon = playing ? icons::mediaPause(20) : icons::mediaPlay(20);
        play_->tooltip = playing ? "Pause" : "Play";
        play_->setEnabled(player_ || !queue_.empty());
        stop_->setEnabled(player_ != nullptr);
        previous_->setEnabled(!queue_.empty());
        next_->setEnabled(!queue_.empty());
        play_->repaint();
    }
    void release() {
        display_->attach(nullptr);
        player_.reset();
        seek_->setEnabled(false);
    }

    Display* display_;
    Slider *seek_, *volume_;
    ListView* list_;
    Button *previous_, *play_, *stop_, *next_;
    std::vector<std::string> queue_;
    std::string loaded_;
    std::unique_ptr<media::Player> player_;
    bool seeking_ = false;
    Timer tick_;
};

}  // namespace

std::unique_ptr<AppWindow> makeMediaPlayer(const std::string& file) { return std::make_unique<MediaPlayerApp>(file); }
