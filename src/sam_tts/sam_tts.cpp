// SPDX-License-Identifier: GPL-2.0-or-later

#include "sam_tts.hpp"

#include <cstring>

namespace ui {

namespace {

bool equals_ci(const char* a, const char* b) {
    while (*a && *b) {
        char ca = (*a >= 'a' && *a <= 'z') ? static_cast<char>(*a - 'a' + 'A') : *a;
        char cb = (*b >= 'a' && *b <= 'z') ? static_cast<char>(*b - 'a' + 'A') : *b;
        if (ca != cb) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

void trim_copy(const char* src, char* dst, size_t cap) {
    if (cap == 0) return;
    while (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n') ++src;
    size_t len = strlen(src);
    while (len > 0 && (src[len - 1] == ' ' || src[len - 1] == '\t' ||
                       src[len - 1] == '\r' || src[len - 1] == '\n')) {
        --len;
    }
    if (len >= cap) len = cap - 1;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

}  // namespace

/* PhraseHistoryWidget *****************************************************/

void PhraseHistoryWidget::push_front(const char* phrase) {
    char clean[kMaxLen];
    trim_copy(phrase, clean, sizeof(clean));
    if (clean[0] == '\0') return;

    // Remove existing duplicate (case-insensitive)
    size_t existing = count_;
    for (size_t i = 0; i < count_; ++i) {
        if (equals_ci(items_[i], clean)) {
            existing = i;
            break;
        }
    }

    size_t limit = (existing < count_) ? existing : ((count_ < kMaxItems) ? count_ : (kMaxItems - 1));
    for (size_t i = limit; i > 0; --i) {
        memcpy(items_[i], items_[i - 1], kMaxLen);
    }
    memcpy(items_[0], clean, kMaxLen);

    if (existing == count_ && count_ < kMaxItems) {
        ++count_;
    }

    selected_ = 0;
    scroll_ = 0;
    set_dirty();
}

void PhraseHistoryWidget::append_loaded(const char* phrase) {
    if (count_ >= kMaxItems) return;
    char clean[kMaxLen];
    trim_copy(phrase, clean, sizeof(clean));
    if (clean[0] == '\0') return;

    for (size_t i = 0; i < count_; ++i) {
        if (equals_ci(items_[i], clean)) return;
    }
    memcpy(items_[count_], clean, kMaxLen);
    ++count_;
    set_dirty();
}

void PhraseHistoryWidget::set_selected(size_t idx) {
    if (count_ == 0) return;
    if (idx >= count_) idx = count_ - 1;
    selected_ = idx;
    const size_t vis = visible_rows();
    if (selected_ < scroll_) {
        scroll_ = selected_;
    } else if (selected_ >= scroll_ + vis) {
        scroll_ = selected_ - vis + 1;
    }
    set_dirty();
}

void PhraseHistoryWidget::paint(Painter& painter) {
    const Rect r = screen_rect();
    const Color bg = Theme::getInstance()->bg_darkest->background;
    painter.fill_rectangle(r, bg);
    painter.fill_rectangle({r.left(), r.top(), r.width(), 1}, Color::dark_grey());

    const size_t vis = visible_rows();
    const bool focused = has_focus();
    const size_t max_chars = (r.width() > 28) ? static_cast<size_t>((r.width() - 28) / 8) : 1U;

    for (size_t row = 0; row < vis; ++row) {
        const size_t idx = scroll_ + row;
        if (idx >= count_) break;

        const Coord y = static_cast<Coord>(r.top() + 2 + static_cast<Coord>(row) * kRowHeight);
        const bool is_sel = (idx == selected_);
        const Color row_bg = is_sel ? (focused ? Color::dark_blue() : Color(32, 36, 44)) : bg;

        if (is_sel) {
            painter.fill_rectangle({r.left(), y, r.width(), kRowHeight}, row_bg);
        }

        char num[4] = {static_cast<char>('1' + idx), '.', ' ', '\0'};
        const Style st_num{style().font, row_bg, is_sel ? Color::yellow() : Color::cyan()};
        const Style st_txt{style().font, row_bg, is_sel ? Color::white() : Color::light_grey()};
        painter.draw_string({r.left() + 4, y}, st_num, num);

        char line[kMaxLen];
        memcpy(line, items_[idx], sizeof(line));
        if (strlen(line) > max_chars) {
            if (max_chars > 2) {
                line[max_chars - 1] = '.';
                line[max_chars] = '\0';
            } else {
                line[max_chars] = '\0';
            }
        }
        painter.draw_string({r.left() + 24, y}, st_txt, line);
    }

    if (count_ > vis && r.height() > 8) {
        const Coord bar_area = static_cast<Coord>(r.height() - 4);
        const Coord thumb_h = static_cast<Coord>((bar_area * vis) / count_);
        const Coord eff_h = (thumb_h < 8) ? 8 : thumb_h;
        const Coord thumb_y = static_cast<Coord>(r.top() + 2 + ((bar_area - eff_h) * scroll_) / (count_ - vis));
        painter.fill_rectangle({r.right() - 3, thumb_y, 2, eff_h}, focused ? Color::cyan() : Color::dark_grey());
    }
}

bool PhraseHistoryWidget::on_key(KeyEvent event) {
    if (count_ == 0) return false;
    if (event == KeyEvent::Down) {
        if (selected_ + 1 < count_) {
            set_selected(selected_ + 1);
        }
        return true;
    }
    if (event == KeyEvent::Up) {
        if (selected_ > 0) {
            set_selected(selected_ - 1);
            return true;
        }
        return false;  // Release focus upward
    }
    if (event == KeyEvent::Select) {
        if (on_activate) {
            on_activate(items_[selected_]);
        }
        return true;
    }
    return false;
}

bool PhraseHistoryWidget::on_encoder(EncoderEvent delta) {
    if (count_ == 0 || delta == 0) return false;
    int32_t next = static_cast<int32_t>(selected_) + delta;
    if (next < 0) next = 0;
    if (next >= static_cast<int32_t>(count_)) next = static_cast<int32_t>(count_ - 1);
    set_selected(static_cast<size_t>(next));
    return true;
}

bool PhraseHistoryWidget::on_touch(TouchEvent event) {
    if (event.type == TouchEvent::Type::Start) {
        focus();
        const Rect r = screen_rect();
        if (count_ > 0 && event.point.y() >= r.top() + 2) {
            const size_t row = static_cast<size_t>((event.point.y() - (r.top() + 2)) / kRowHeight);
            if (scroll_ + row < count_) {
                set_selected(scroll_ + row);
                if (on_activate) {
                    on_activate(items_[selected_]);
                }
            }
        }
        return true;
    }
    return false;
}

/* SamTtsView **************************************************************/

SamTtsView::SamTtsView(NavigationView& nav)
    : nav_{nav} {
    set_style(Theme::getInstance()->bg_darkest);

    // Dynamic layout for any PortaPack screen resolution (240x320, 320x240, etc.)
    const Coord sw = static_cast<Coord>(UI_POS_MAXWIDTH);
    const Coord sh = static_cast<Coord>(UI_POS_MAXHEIGHT - 16);
    const Coord btn_gap = 6;
    const Coord btn_w = static_cast<Coord>((sw - 8 - 2 * btn_gap) / 3);

    bar_audio.set_parent_rect({144, 6, static_cast<Dim>(sw > 156 ? (sw - 148) : 16), 10});
    text_current.set_parent_rect({4, 22, static_cast<Dim>(sw - 8), 16});

    btn_edit.set_parent_rect({4, 42, btn_w, 22});
    btn_speak.set_parent_rect({static_cast<Coord>(4 + btn_w + btn_gap), 42, btn_w, 22});
    btn_stop.set_parent_rect({static_cast<Coord>(4 + 2 * (btn_w + btn_gap)), 42, btn_w, 22});

    label_history.set_parent_rect({4, 88, static_cast<Dim>(sw - 8), 16});
    const Coord list_y = 104;
    const Coord status_h = 18;
    const Coord list_h = (sh > list_y + status_h + 16) ? static_cast<Coord>(sh - list_y - status_h) : 32;
    list_history.set_parent_rect({0, list_y, sw, list_h});
    text_status.set_parent_rect({4, static_cast<Coord>(sh - 16), static_cast<Dim>(sw - 8), 16});

    text_current.set_style(Theme::getInstance()->fg_cyan);
    label_history.set_style(Theme::getInstance()->fg_light);

    add_children({
        &label_vol,
        &field_volume,
        &label_voice,
        &field_voice,
        &bar_audio,
        &text_current,
        &btn_edit,
        &btn_speak,
        &btn_stop,
        &label_spd,
        &field_speed,
        &label_pit,
        &field_pitch,
        &label_sing,
        &field_sing,
        &label_history,
        &list_history,
        &text_status,
    });

    apply_preset(0);
    field_sing.set_selected_index(0);

    load_history();
    edit_buf_ = list_history.selected_item();
    update_current_preview();

    field_voice.on_change = [this](size_t idx, OptionsField::value_t) {
        apply_preset(idx);
    };

    btn_edit.on_select = [this](Button&) {
        open_text_editor();
    };

    btn_speak.on_select = [this](Button&) {
        speak_text(edit_buf_.c_str());
    };

    btn_stop.on_select = [this](Button&) {
        stop_speech();
    };

    list_history.on_activate = [this](const char* phrase) {
        edit_buf_ = phrase;
        update_current_preview();
        speak_text(phrase);
    };

    // Launch embedded Cortex-M4 SAM synthesizer baseband + 24 kHz audio output
    ipc_ = {};
    ipc_.speed = static_cast<uint8_t>(field_speed.value());
    ipc_.pitch = static_cast<uint8_t>(field_pitch.value());
    ipc_.mouth = mouth_;
    ipc_.throat = throat_;

    if (!baseband::run_image(ipc_)) {
        bb_ok_ = false;
        text_status.set_style(Theme::getInstance()->fg_red);
        text_status.set("BB ERR: SAM baseband failed");
        return;
    }

    bb_ok_ = true;
    audio::set_rate(audio::Rate::Hz_24000);
    audio::output::start();

    text_status.set_style(Theme::getInstance()->fg_green);
    text_status.set("Ready (real-time SAM 24kHz)");
}

SamTtsView::~SamTtsView() {
    if (bb_ok_) {
        ipc_.stop_seq = ipc_.stop_seq + 1U;
        baseband::signal();
        baseband::shutdown();
    }
    audio::output::stop();
    Theme::destroy();
}

void SamTtsView::focus() {
    btn_speak.focus();
}

void SamTtsView::apply_preset(size_t idx) {
    constexpr size_t kCount = sizeof(kPresets) / sizeof(kPresets[0]);
    if (idx >= kCount) idx = 0;
    const auto& p = kPresets[idx];
    field_speed.set_value(p.speed);
    field_pitch.set_value(p.pitch);
    mouth_ = p.mouth;
    throat_ = p.throat;
}

void SamTtsView::update_current_preview() {
    const size_t max_chars = (UI_POS_MAXWIDTH > 24) ? static_cast<size_t>((UI_POS_MAXWIDTH - 16) / 8) : 16U;
    std::string disp = "> " + edit_buf_;
    if (disp.size() > max_chars) {
        disp.resize(max_chars - 1);
        disp.push_back('.');
    }
    text_current.set(disp);
}

void SamTtsView::open_text_editor() {
    text_prompt(
        nav_,
        edit_buf_,
        PhraseHistoryWidget::kMaxLen - 1,
        ENTER_KEYBOARD_MODE_ALPHA,
        [this](std::string& entered) {
            char clean[PhraseHistoryWidget::kMaxLen];
            trim_copy(entered.c_str(), clean, sizeof(clean));
            if (clean[0] != '\0') {
                edit_buf_ = clean;
                list_history.push_front(clean);
                save_history();
                update_current_preview();
                speak_text(clean);
            }
        });
}

void SamTtsView::speak_text(const char* phrase) {
    if (!bb_ok_) return;
    char clean[SamTtsIPC::kMaxTextLen];
    trim_copy(phrase, clean, sizeof(clean));
    if (clean[0] == '\0') {
        text_status.set_style(Theme::getInstance()->fg_yellow);
        text_status.set("Empty text");
        return;
    }

    memcpy(ipc_.text, clean, sizeof(ipc_.text));
    ipc_.speed = static_cast<uint8_t>(field_speed.value());
    ipc_.pitch = static_cast<uint8_t>(field_pitch.value());
    ipc_.mouth = mouth_;
    ipc_.throat = throat_;
    ipc_.singmode = static_cast<uint8_t>(field_sing.selected_index_value());
    ipc_.speak_seq = ipc_.speak_seq + 1U;
    baseband::signal();

    text_status.set_style(Theme::getInstance()->fg_cyan);
    text_status.set("Speaking...");
}

void SamTtsView::stop_speech() {
    if (!bb_ok_) return;
    ipc_.stop_seq = ipc_.stop_seq + 1U;
    baseband::signal();
    bar_audio.set_value(0);
    text_status.set_style(Theme::getInstance()->fg_yellow);
    text_status.set("Stopped");
}

void SamTtsView::on_baseband_event() {
    if (!bb_ok_) return;
    bar_audio.set_value(ipc_.audio_level);

    if (ipc_.state == SamTtsIPC::kStateSpeaking) {
        text_status.set_style(Theme::getInstance()->fg_cyan);
        text_status.set("Speaking...");
    } else if (ipc_.state == SamTtsIPC::kStateError) {
        text_status.set_style(Theme::getInstance()->fg_red);
        text_status.set("SAM phoneme error");
    } else {
        text_status.set_style(Theme::getInstance()->fg_green);
        text_status.set("Ready");
    }
}

void SamTtsView::load_history() {
    list_history.clear();

    File f;
    if (!f.open(u"SETTINGS/sam_tts.txt")) {
        char buf[640];
        auto res = f.read(buf, sizeof(buf) - 1);
        if (res.is_ok()) {
            buf[res.value()] = '\0';
            char* p = buf;
            while (*p && list_history.count() < PhraseHistoryWidget::kMaxItems) {
                char* nl = strchr(p, '\n');
                if (nl) *nl = '\0';
                list_history.append_loaded(p);
                if (!nl) break;
                p = nl + 1;
            }
        }
    }

    // Seed with classic default English phrases on first launch
    if (list_history.count() == 0) {
        list_history.append_loaded("HELLO PORTAPACK");
        list_history.append_loaded("I AM SAM");
        list_history.append_loaded("MAYHEM SYSTEM ONLINE");
        list_history.append_loaded("ALL SYSTEMS NOMINAL");
        list_history.append_loaded("CQ CQ THIS IS PORTAPACK");
    }
}

void SamTtsView::save_history() {
    File f;
    if (f.create(u"SETTINGS/sam_tts.txt")) {
        return;
    }
    for (size_t i = 0; i < list_history.count(); ++i) {
        const char* s = list_history.item(i);
        const size_t len = strlen(s);
        if (len > 0) {
            f.write(s, len);
            f.write("\n", 1);
        }
    }
}

}  // namespace ui

extern "C" void initialize(const standalone_application_api_t& api) {
    _api = &api;
    context = new ui::Context();
    standaloneViewMirror = new ui::StandaloneViewMirror(
        *context,
        {0, 16, static_cast<ui::Dim>(UI_POS_MAXWIDTH), static_cast<ui::Dim>(UI_POS_MAXHEIGHT - 16)});
    standaloneViewMirror->push<ui::SamTtsView>();
}
