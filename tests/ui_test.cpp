// SPDX-License-Identifier: GPL-3.0-or-later
// Headless-display checks for the window: ellipsized OS line, Force Close
// keyboard popup, a scrollbar that is not an overlay, and LCOS System as
// the last row inside the application list.
#include "about_logic.hpp"
#include "app_row.hpp"
#include "main_window.hpp"
#include "window_enum.hpp"

#include <gdk/gdkkeysyms.h>
#include <giomm/desktopappinfo.h>
#include <gtk/gtk.h>
#include <gtkmm/main.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <unistd.h>
#include <vector>
#include <gdk/gdk.h>

#ifndef LUNDUKE_ABOUT_FIXTURE_DIR
#define LUNDUKE_ABOUT_FIXTURE_DIR ""
#endif

namespace {

int g_failures = 0;

void check(bool cond, const char* expr, int line) {
  if (cond) return;
  std::cerr << "FAIL " << line << ": " << expr << "\n";
  ++g_failures;
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __LINE__)

void drain() {
  while (gtk_events_pending()) gtk_main_iteration();
}

// Round 15 A-2: poll with a wall-clock deadline instead of a fixed number of
// short tries, so a busy CI box (parallel suites, ASan) does not see false
// failures. Returns as soon as ready() is true; the deadline only matters
// when it never becomes true.
constexpr int kUiDeadlineMs = 5000;
template <typename Pred>
bool wait_for(Pred ready, int deadline_ms = kUiDeadlineMs) {
  const gint64 end = g_get_monotonic_time() + static_cast<gint64>(deadline_ms) * 1000;
  for (;;) {
    drain();
    if (ready()) return true;
    if (g_get_monotonic_time() >= end) return false;
    g_usleep(10000);
  }
}

void walk(Gtk::Widget& widget, const std::function<void(Gtk::Widget&)>& fn);

GdkDevice* seat_device(bool keyboard) {
  GdkDisplay* display = gdk_display_get_default();
  if (!display) return nullptr;
  GdkSeat* seat = gdk_display_get_default_seat(display);
  if (!seat) return nullptr;
  return keyboard ? gdk_seat_get_keyboard(seat) : gdk_seat_get_pointer(seat);
}

void send_button(Gtk::Widget& widget, guint button) {
  auto window = widget.get_window();
  if (!window) return;
  GdkEvent* event = gdk_event_new(GDK_BUTTON_PRESS);
  event->button.window = GDK_WINDOW(g_object_ref(window->gobj()));
  event->button.send_event = TRUE;
  event->button.button = button;
  event->button.time = GDK_CURRENT_TIME;
  event->button.x = 4;
  event->button.y = 4;
  if (GdkDevice* device = seat_device(false)) gdk_event_set_device(event, device);
  gtk_widget_event(widget.gobj(), event);
  gdk_event_free(event);
}

void send_key(Gtk::Widget& widget, guint keyval, guint state) {
  auto window = widget.get_window();
  if (!window) return;
  GdkEvent* event = gdk_event_new(GDK_KEY_PRESS);
  event->key.window = GDK_WINDOW(g_object_ref(window->gobj()));
  event->key.send_event = TRUE;
  event->key.keyval = keyval;
  event->key.state = static_cast<GdkModifierType>(state);
  event->key.time = GDK_CURRENT_TIME;
  if (GdkDevice* device = seat_device(true)) gdk_event_set_device(event, device);
  gtk_widget_event(widget.gobj(), event);
  gdk_event_free(event);
}

std::vector<Gtk::Label*> labels_of(Gtk::Widget& widget) {
  std::vector<Gtk::Label*> out;
  walk(widget, [&](Gtk::Widget& child) {
    if (auto* label = dynamic_cast<Gtk::Label*>(&child)) out.push_back(label);
  });
  return out;
}

Gtk::Label* find_label(Gtk::Widget& widget, const std::string& text) {
  for (Gtk::Label* label : labels_of(widget)) {
    if (label->get_text() == text) return label;
  }
  return nullptr;
}

void walk(Gtk::Widget& widget, const std::function<void(Gtk::Widget&)>& fn) {
  fn(widget);
  if (auto* container = dynamic_cast<Gtk::Container*>(&widget)) {
    for (Gtk::Widget* child : container->get_children()) {
      if (child) walk(*child, fn);
    }
  }
}

bool inside_scrolled(Gtk::Widget& widget) {
  for (Gtk::Widget* parent = widget.get_parent(); parent; parent = parent->get_parent()) {
    if (dynamic_cast<Gtk::ScrolledWindow*>(parent)) return true;
  }
  return false;
}

bool inside_list_box(Gtk::Widget& widget) {
  for (Gtk::Widget* parent = &widget; parent; parent = parent->get_parent()) {
    if (parent->get_style_context()->has_class("platinum-list")) return true;
  }
  return false;
}

Gtk::Box* find_list_box(Gtk::Widget& widget) {
  Gtk::Box* list = nullptr;
  walk(widget, [&](Gtk::Widget& child) {
    if (list) return;
    if (!child.get_style_context()->has_class("platinum-list")) return;
    if (auto* box = dynamic_cast<Gtk::Box*>(&child)) list = box;
  });
  return list;
}

std::vector<lundukeabout::AppRow*> rows_in_list(Gtk::Widget& widget) {
  std::vector<lundukeabout::AppRow*> rows;
  Gtk::Box* list = find_list_box(widget);
  if (!list) return rows;
  for (Gtk::Widget* child : list->get_children()) {
    if (auto* row = dynamic_cast<lundukeabout::AppRow*>(child)) rows.push_back(row);
  }
  return rows;
}

void test_info_label() {
  const std::string long_name =
      "OS Version:  Lunduke Computer Operating System 0.9 "
      "(Devuan GNU/Linux preview with an extremely long pretty name for layout)";
  Gtk::Window window;
  Gtk::Box box(Gtk::ORIENTATION_HORIZONTAL, 0);
  Gtk::Label ellipsized;
  Gtk::Label plain;
  lundukeabout::set_info_label(ellipsized, long_name);
  plain.set_text(long_name);
  box.pack_start(ellipsized, Gtk::PACK_SHRINK);
  box.pack_start(plain, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();
  CHECK(ellipsized.get_ellipsize() == Pango::ELLIPSIZE_END);
  CHECK(ellipsized.get_max_width_chars() == 36);
  CHECK(ellipsized.get_tooltip_text() == long_name);
  int min_w = 0;
  int nat_w = 0;
  int plain_min = 0;
  int plain_nat = 0;
  ellipsized.get_preferred_width(min_w, nat_w);
  plain.get_preferred_width(plain_min, plain_nat);
  CHECK(min_w > 0);
  CHECK(min_w < plain_min);
  CHECK(nat_w < plain_nat);
  window.hide();
  drain();
}

void test_menu_key() {
  lundukeabout::AppEntry entry;
  entry.name = "My_App";
  entry.tooltip = "Doc";
  entry.pid = 42;
  entry.comm = "testwin";
  entry.identity_ok = true;
  entry.rss_known = true;
  entry.rss_kb = 200;
  lundukeabout::AppEntry other_entry = entry;
  other_entry.name = "Keeper";
  other_entry.pid = 43;
  Gtk::Window window;
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* row = Gtk::manage(new lundukeabout::AppRow(entry));
  auto* other = Gtk::manage(new lundukeabout::AppRow(other_entry));
  box.pack_start(*row, Gtk::PACK_SHRINK);
  box.pack_start(*other, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();
  const std::string tip = row->get_tooltip_text();
  CHECK(tip.find("Right-click or press the Menu key or Shift+F10 to Force Close") !=
        std::string::npos);
  CHECK(tip.find("Shift+F10") != std::string::npos);
  CHECK(tip.find("Doc") != std::string::npos);
  CHECK(row->get_can_focus());
  // Focus inside the window. A display with no window manager never reports
  // has_toplevel_focus(), and that must not fail the test.
  row->grab_focus();
  drain();
  CHECK(row->is_focus());
  CHECK(row->has_focus() == window.has_toplevel_focus());
  g_signal_emit_by_name(window.gobj(), "move-focus", GTK_DIR_TAB_FORWARD);
  drain();
  CHECK(other->is_focus());
  row->grab_focus();
  drain();
  CHECK(row->is_focus());

  CHECK(row->get_has_tooltip());
  send_key(*row, GDK_KEY_Menu, 0);
  drain();
  CHECK(row->menu_posted());
  CHECK(!other->menu_posted());
  // Round 13 (A-2): no row tooltip while the Force Close menu is up.
  CHECK(!row->tooltips_enabled());
  CHECK(!row->get_has_tooltip());
  row->dismiss_menu();
  drain();
  CHECK(row->tooltips_enabled() && row->get_has_tooltip());

  window.hide();
  drain();
}

lundukeabout::AppEntry closable_entry(const std::string& name, pid_t pid) {
  lundukeabout::AppEntry entry;
  entry.name = name;
  entry.tooltip = name;
  entry.pid = pid;
  entry.comm = "testwin";
  entry.identity_ok = true;
  entry.rss_known = true;
  entry.rss_kb = 200;
  return entry;
}

void test_click_and_keys_agree() {
  lundukeabout::AppEntry first = closable_entry("Keeper", 43);
  lundukeabout::AppEntry second = closable_entry("GhostWin", 44);
  lundukeabout::AppEntry blocked = closable_entry("xfce4-panel", 45);
  blocked.protected_app = true;
  blocked.protect_reason = "Desktop panel";
  blocked.comm = "xfce4-panel";

  Gtk::Window window;
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* row_a = Gtk::manage(new lundukeabout::AppRow(first));
  auto* row_b = Gtk::manage(new lundukeabout::AppRow(second));
  auto* row_c = Gtk::manage(new lundukeabout::AppRow(blocked));
  box.pack_start(*row_a, Gtk::PACK_SHRINK);
  box.pack_start(*row_b, Gtk::PACK_SHRINK);
  box.pack_start(*row_c, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();
  CHECK(row_a->get_window());
  CHECK(row_b->get_window());

  row_a->grab_focus();
  drain();
  CHECK(row_a->is_focus());

  send_button(*row_b, 1);
  drain();
  CHECK(row_b->is_focus());
  CHECK(!row_a->is_focus());
  CHECK(!row_b->menu_posted());

  send_key(*row_a, GDK_KEY_Menu, 0);
  drain();
  CHECK(!row_a->menu_posted());
  CHECK(row_b->is_focus());

  send_key(*row_b, GDK_KEY_Menu, 0);
  drain();
  CHECK(row_b->menu_posted());
  CHECK(!row_a->menu_posted());

  window.hide();
  drain();

  Gtk::Window shift_window;
  Gtk::Box shift_box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* shift_a = Gtk::manage(new lundukeabout::AppRow(first));
  auto* shift_b = Gtk::manage(new lundukeabout::AppRow(second));
  shift_box.pack_start(*shift_a, Gtk::PACK_SHRINK);
  shift_box.pack_start(*shift_b, Gtk::PACK_SHRINK);
  shift_window.add(shift_box);
  shift_window.show_all();
  drain();
  shift_a->grab_focus();
  drain();
  send_button(*shift_b, 1);
  drain();
  CHECK(shift_b->is_focus());
  send_key(*shift_b, GDK_KEY_F10, GDK_SHIFT_MASK);
  drain();
  CHECK(shift_b->menu_posted());
  CHECK(!shift_a->menu_posted());
  send_key(*shift_b, GDK_KEY_F10, 0);
  drain();
  CHECK(!shift_a->menu_posted());
  shift_window.hide();
  drain();

  Gtk::Window click_window;
  Gtk::Box click_box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* click_a = Gtk::manage(new lundukeabout::AppRow(first));
  auto* click_b = Gtk::manage(new lundukeabout::AppRow(second));
  click_box.pack_start(*click_a, Gtk::PACK_SHRINK);
  click_box.pack_start(*click_b, Gtk::PACK_SHRINK);
  click_window.add(click_box);
  click_window.show_all();
  drain();
  click_a->grab_focus();
  drain();
  send_button(*click_b, 3);
  drain();
  CHECK(click_b->is_focus());
  CHECK(click_b->menu_posted());
  CHECK(!click_a->menu_posted());
  click_window.hide();
  drain();

  Gtk::Window blocked_window;
  Gtk::Box blocked_box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* open_row = Gtk::manage(new lundukeabout::AppRow(first));
  auto* shut_row = Gtk::manage(new lundukeabout::AppRow(blocked));
  blocked_box.pack_start(*open_row, Gtk::PACK_SHRINK);
  blocked_box.pack_start(*shut_row, Gtk::PACK_SHRINK);
  blocked_window.add(blocked_box);
  blocked_window.show_all();
  drain();
  open_row->grab_focus();
  drain();
  send_button(*shut_row, 1);
  drain();
  CHECK(shut_row->is_focus());
  send_key(*shut_row, GDK_KEY_Menu, 0);
  drain();
  CHECK(shut_row->menu_posted());
  CHECK(!open_row->menu_posted());
  CHECK(shut_row->get_tooltip_text().find("Force Close") == std::string::npos);
  CHECK(shut_row->get_tooltip_text() == "Desktop panel");
  blocked_window.hide();
  drain();
}

void test_unclosable_tooltip() {
  lundukeabout::AppEntry panel;
  panel.name = "xfce4-panel";
  panel.tooltip = "xfce4-panel";
  panel.pid = 80;
  panel.protected_app = true;
  panel.protect_reason = "Desktop panel";
  panel.comm = "xfce4-panel";
  panel.identity_ok = true;

  lundukeabout::AppEntry ghost;
  ghost.name = "GhostWin";
  ghost.tooltip = "GhostWin";
  ghost.pid = 0;
  ghost.protect_reason = "No process ID";

  lundukeabout::AppEntry system;
  system.name = "LCOS System";
  system.tooltip = "LCOS System\nUnclamped remainder: -5 kB";
  system.pid = 0;
  system.protected_app = true;
  system.protect_reason = "LCOS System";

  Gtk::Window window;
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* panel_row = Gtk::manage(new lundukeabout::AppRow(panel));
  auto* ghost_row = Gtk::manage(new lundukeabout::AppRow(ghost));
  auto* system_row = Gtk::manage(new lundukeabout::AppRow(system));
  box.pack_start(*panel_row, Gtk::PACK_SHRINK);
  box.pack_start(*ghost_row, Gtk::PACK_SHRINK);
  box.pack_start(*system_row, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();

  CHECK(panel_row->get_tooltip_text() == "Desktop panel");
  CHECK(ghost_row->get_tooltip_text() == "No process ID");
  CHECK(system_row->get_tooltip_text() == "LCOS System\nUnclamped remainder: -5 kB");
  CHECK(panel_row->get_tooltip_text().find("Force Close") == std::string::npos);
  CHECK(ghost_row->get_tooltip_text().find("Menu key") == std::string::npos);
  CHECK(system_row->get_tooltip_text().find("Force Close") == std::string::npos);
  window.hide();
  drain();
}

void test_distinguish_column() {
  const std::string long_name =
      "An Extremely Long Application Class Name That Will Not Fit In The Row";
  lundukeabout::AppEntry a = closable_entry(long_name + " (pid 6804)", 6804);
  a.distinguish = "pid 6804";
  a.tooltip = long_name;
  lundukeabout::AppEntry b = closable_entry(long_name + " (pid 6808)", 6808);
  b.distinguish = "pid 6808";
  b.tooltip = long_name;

  Gtk::Window window;
  window.set_default_size(520, 160);
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* row_a = Gtk::manage(new lundukeabout::AppRow(a));
  auto* row_b = Gtk::manage(new lundukeabout::AppRow(b));
  box.pack_start(*row_a, Gtk::PACK_SHRINK);
  box.pack_start(*row_b, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();

  Gtk::Label* name_a = find_label(*row_a, long_name);
  Gtk::Label* pid_a = find_label(*row_a, "pid 6804");
  Gtk::Label* name_b = find_label(*row_b, long_name);
  Gtk::Label* pid_b = find_label(*row_b, "pid 6808");
  CHECK(name_a != nullptr);
  CHECK(pid_a != nullptr);
  CHECK(name_b != nullptr);
  CHECK(pid_b != nullptr);
  if (name_a && name_b) {
    CHECK(name_a->get_text() == name_b->get_text());
    CHECK(name_a->get_ellipsize() == Pango::ELLIPSIZE_END);
  }
  if (pid_a && pid_b) {
    CHECK(pid_a->get_ellipsize() == Pango::ELLIPSIZE_NONE);
    CHECK(pid_b->get_ellipsize() == Pango::ELLIPSIZE_NONE);
    CHECK(pid_a->get_visible());
    CHECK(pid_b->get_visible());
    CHECK(pid_a->get_text() != pid_b->get_text());
  }
  if (pid_a && name_a && row_a->get_allocated_height() > 1) {
    const int height = std::max(36, row_a->get_allocated_height());
    row_a->size_allocate(Gtk::Allocation(0, 0, 420, height));
    int pid_min = 0;
    int pid_nat = 0;
    pid_a->get_preferred_width(pid_min, pid_nat);
    CHECK(pid_a->get_allocated_width() + 1 >= pid_nat);
    int name_min = 0;
    int name_nat = 0;
    name_a->get_preferred_width(name_min, name_nat);
    CHECK(name_nat > name_a->get_allocated_width());
  }
  const std::string tip_a = row_a->get_tooltip_text();
  const std::string tip_b = row_b->get_tooltip_text();
  CHECK(tip_a.find("pid 6804") != std::string::npos);
  CHECK(tip_b.find("pid 6808") != std::string::npos);
  CHECK(tip_a.find(long_name) != std::string::npos);
  CHECK(tip_a.find("Right-click or press the Menu key or Shift+F10 to Force Close") !=
        std::string::npos);
  CHECK(tip_a.find("Shift+F10") != std::string::npos);
  CHECK(tip_a != tip_b);
  window.hide();
  drain();
}

struct FocusSample {
  int focus = 0;
  int white = 0;
  int dark = 0;
  int total = 0;
  int r = -1;
  int g = -1;
  int b = -1;
  bool ok = false;
};

FocusSample sample_row_background(Gtk::Widget& widget) {
  FocusSample out;
  auto window = widget.get_window();
  if (!window) return out;
  const int width = widget.get_allocated_width();
  const int height = widget.get_allocated_height();
  if (width < 16 || height < 8) return out;
  Glib::RefPtr<Gdk::Pixbuf> pix;
  try {
    pix = Gdk::Pixbuf::create(window, 0, 0, width, height);
  } catch (const Glib::Error&) {
    return out;
  }
  if (!pix || pix->get_n_channels() < 3) return out;
  const int n = pix->get_n_channels();
  const int stride = pix->get_rowstride();
  const guint8* pixels = pix->get_pixels();
  for (int y = 0; y < pix->get_height(); ++y) {
    for (int x = 0; x < pix->get_width(); ++x) {
      const guint8* p = pixels + y * stride + x * n;
      if (p[0] < 80 && p[1] < 80 && p[2] < 80) ++out.dark;
    }
  }
  // Middle of the row, clear of the short name on the left and the RAM
  // caption on the right.
  const int x0 = width / 2 - 4;
  const int x1 = width / 2 + 4;
  for (int y = 0; y < pix->get_height(); ++y) {
    for (int x = x0; x < x1 && x < pix->get_width(); ++x) {
      if (x < 0) continue;
      const guint8* p = pixels + y * stride + x * n;
      ++out.total;
      if (out.r < 0) {
        out.r = p[0];
        out.g = p[1];
        out.b = p[2];
      }
      const int dr = static_cast<int>(p[0]) - 0xE4;
      const int dg = static_cast<int>(p[1]) - 0xEA;
      const int db = static_cast<int>(p[2]) - 0xF6;
      if (dr >= -4 && dr <= 4 && dg >= -4 && dg <= 4 && db >= -4 && db <= 4) ++out.focus;
      if (p[0] >= 250 && p[1] >= 250 && p[2] >= 250) ++out.white;
    }
  }
  out.ok = out.total > 0;
  return out;
}

void settle_draw(Gtk::Widget& widget) {
  widget.queue_draw();
  drain();
  if (auto window = widget.get_window()) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    gdk_window_process_updates(window->gobj(), TRUE);
#pragma GCC diagnostic pop
  }
  if (GdkDisplay* display = gdk_display_get_default()) gdk_display_flush(display);
  drain();
}

void test_row_focus_visible() {
  lundukeabout::AppEntry first = closable_entry("Keeper", 43);
  lundukeabout::AppEntry second = closable_entry("GhostWin", 44);
  Gtk::Window window;
  window.set_default_size(520, 160);
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  box.set_hexpand(true);
  auto* row_a = Gtk::manage(new lundukeabout::AppRow(first));
  auto* row_b = Gtk::manage(new lundukeabout::AppRow(second));
  row_a->set_hexpand(true);
  row_b->set_hexpand(true);
  row_a->set_size_request(480, 36);
  row_b->set_size_request(480, 36);
  box.pack_start(*row_a, Gtk::PACK_SHRINK);
  box.pack_start(*row_b, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();

  row_a->grab_focus();
  FocusSample focused;
  FocusSample idle;
  wait_for([&] {
    settle_draw(*row_a);
    settle_draw(*row_b);
    focused = sample_row_background(*row_a);
    idle = sample_row_background(*row_b);
    return focused.ok && idle.ok && focused.total > 0 && focused.focus * 2 >= focused.total &&
           focused.dark > 0 && idle.white * 2 >= idle.total;
  });
  CHECK(row_a->is_focus());
  CHECK(!row_b->is_focus());
  if (!focused.ok || focused.focus * 2 < focused.total) {
    std::cerr << "focused row pixels r=" << focused.r << " g=" << focused.g
              << " b=" << focused.b << " focus=" << focused.focus
              << " white=" << focused.white << " total=" << focused.total << "\n";
  }
  CHECK(focused.ok);
  CHECK(focused.total > 0);
  CHECK(focused.focus * 2 >= focused.total);
  CHECK(focused.dark > 0);
  CHECK(idle.ok);
  CHECK(idle.white * 2 >= idle.total);
  CHECK(idle.focus * 4 < idle.total + 4);

  g_signal_emit_by_name(window.gobj(), "move-focus", GTK_DIR_TAB_FORWARD);
  drain();
  CHECK(row_b->is_focus());
  CHECK(!row_a->is_focus());
  FocusSample now_b;
  FocusSample now_a;
  wait_for([&] {
    settle_draw(*row_a);
    settle_draw(*row_b);
    now_b = sample_row_background(*row_b);
    now_a = sample_row_background(*row_a);
    return now_b.ok && now_a.ok && now_b.focus * 2 >= now_b.total &&
           now_a.white * 2 >= now_a.total;
  });
  if (!now_b.ok || now_b.focus * 2 < now_b.total) {
    std::cerr << "tabbed row pixels r=" << now_b.r << " g=" << now_b.g << " b=" << now_b.b
              << " focus=" << now_b.focus << " white=" << now_b.white
              << " total=" << now_b.total << "\n";
  }
  CHECK(now_b.ok);
  CHECK(now_b.focus * 2 >= now_b.total);
  CHECK(now_a.ok);
  CHECK(now_a.white * 2 >= now_a.total);
  CHECK(now_a.focus * 4 < now_a.total + 4);

  window.hide();
  drain();
}

void test_window_layout() {
  lundukeabout::MainWindow window;
  drain();

  int min_w = 0;
  int min_h = 0;
  window.get_size_request(min_w, min_h);
  CHECK(min_w == 520);
  CHECK(min_h == 360);
  int pref_min_w = 0;
  int pref_nat_w = 0;
  int pref_min_h = 0;
  int pref_nat_h = 0;
  window.get_preferred_width(pref_min_w, pref_nat_w);
  window.get_preferred_height(pref_min_h, pref_nat_h);
  CHECK(pref_min_w <= 520);
  CHECK(pref_min_h <= 360);
  CHECK(pref_nat_w >= pref_min_w);
  CHECK(pref_nat_h >= pref_min_h);
  CHECK(window.get_allocated_width() <= 560);

  bool saw_scroll = false;
  bool overlay = true;
  walk(window, [&](Gtk::Widget& widget) {
    if (auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(&widget)) {
      saw_scroll = true;
      overlay = scroll->get_overlay_scrolling();
    }
  });
  CHECK(saw_scroll);
  CHECK(overlay == false);

  bool saw_os = false;
  walk(window, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (!label) return;
    const std::string text = label->get_text();
    if (text.rfind("OS Version:", 0) != 0) return;
    saw_os = true;
    CHECK(label->get_ellipsize() == Pango::ELLIPSIZE_END);
    CHECK(label->get_max_width_chars() == 36);
    CHECK(label->get_tooltip_text() == text);
  });
  CHECK(saw_os);

  Gtk::Label* system = nullptr;
  wait_for([&] {
    system = nullptr;
    walk(window, [&](Gtk::Widget& widget) {
      auto* label = dynamic_cast<Gtk::Label*>(&widget);
      if (!label) return;
      if (label->get_text() == "LCOS System") system = label;
    });
    return system && system->get_allocated_height() > 1;
  });
  CHECK(system != nullptr);
  if (system) {
    CHECK(inside_scrolled(*system));
    CHECK(inside_list_box(*system));
    CHECK(system->get_mapped());
    if (Gtk::Box* list = find_list_box(window)) {
      for (Gtk::Widget* parent = list; parent; parent = parent->get_parent()) {
        auto* scroll = dynamic_cast<Gtk::ScrolledWindow*>(parent);
        if (!scroll) continue;
        if (auto adj = scroll->get_vadjustment()) {
          const double top = adj->get_upper() - adj->get_page_size();
          adj->set_value(top > 0.0 ? top : 0.0);
          drain();
        }
        break;
      }
    }
    int window_h = window.get_allocated_height();
    int x = 0;
    int y = 0;
    const bool translated = system->translate_coordinates(window, 0, 0, x, y);
    CHECK(translated);
    const int bottom = y + system->get_allocated_height();
    CHECK(system->get_allocated_height() > 1);
    CHECK(y >= 0);
    CHECK(bottom <= window_h);
    const auto live_rows = rows_in_list(window);
    CHECK(!live_rows.empty());
    if (!live_rows.empty()) CHECK(live_rows.back()->entry().name == "LCOS System");
    int outside = 0;
    walk(window, [&](Gtk::Widget& widget) {
      if (dynamic_cast<lundukeabout::AppRow*>(&widget) && !inside_list_box(widget)) ++outside;
    });
    CHECK(outside == 0);
  }

  // Debbie is second, Jon Darrow third, and Steve Rockefeller fourth;
  // Christian Inci is eighth, between Mike Beasley and Jack Beckman;
  // Barble Bapkins is twelfth, between Bob Lorna and AtrusBatleth. The
  // list ends
  // pondo_hound, Bobby Hollingsworth, Otto R. Doll, RussWill, xhighj, R3,
  // naterthegreater, Neil Stevens, Fischer, cowprint, KekPriestess of
  // Kekistan, john-okeefe, Brian Woodruff, Richard Mead, Simon the Floppy
  // Disk Whisperer, Danzo & Delzo (plain text, so the & shows as-is),
  // Lurksmore, MacroPheliac, ClarkP57, deano186, Johnnydollar2, CTG,
  // local_Dave, Mikkel Meinike, SkibidiOhio67 (38th), Darko Kernytsky,
  // Dstahlback, Brad Lavis, William Nichols II, Juan M/Oldplay (plain
  // text, so the / shows as-is),
  // cckaiser, Erik Blaire, The Jake, Ray Trautman, Logan R., Spencer
  // Siemer, Randall McPherson, Phil Allen, Doug Devine, Greg Saltis,
  // Chuck&Rose (plain text, so the & shows as-is), Tony Dip, Leslie K
  // Skidmore II, Oddbrother, Friedrich H. Boettger, Peter K Evans, Eric R
  // Monson, b1tpunk, K. Gibson, David Hover, RWDraper, Jason T, Shelby
  // Roth, wlp3, Alexander Akilov, Shaunn Ersch, Roger Austin, Anton
  // Schenker, GuessEye, WhiteWave.
  // LCOS 1.1 Supporters: "Fuzzy", Debbie, David Rioux, DaGr, Mike Manfredi, M. James, Tony Dip, DebugDave,
  // BMay.first, Kenny B., Ryan Dunson, Killer_Whale, ChrisInVA26, 2DMP3,
  // Anonymous, Iggy B., Jeff Carlton, M. E., Andrew S.
  // Later additions: OAPPR, Joseph Verkin, Jeff, nullman, Shannon Riojas,
  // mcflym, Terrence de Kat, RussWill, Ludwig, Steven S.
  // Since Richard Mead the list wraps past six lines, so the names roll up
  // like movie credits through the six-line area 0.9.6-3 had, inside the
  // same 520×360 window.
  lundukeabout::SupportersNamesView* names = nullptr;
  wait_for([&] {
    names = nullptr;
    walk(window, [&](Gtk::Widget& widget) {
      if (auto* view = dynamic_cast<lundukeabout::SupportersNamesView*>(&widget)) names = view;
    });
    return names && names->get_allocated_width() >= 40 && names->get_allocated_height() > 1 &&
           names->wrapped_content_height() > 0;
  });
  CHECK(names != nullptr);
  if (names) {
    const std::string shown(names->text());
    const std::vector<std::string> expected = {
        "\"Fuzzy\"",
        "Debbie",
        "Jon Darrow",
        "Steve Rockefeller",
        "Steven P.",
        "Chris Hammond",
        "Mike Beasley",
        "Christian Inci",
        "Jack Beckman",
        "Jesse Buschhaus",
        "Bob Lorna",
        "Barble Bapkins",
        "AtrusBatleth",
        "pondo_hound",
        "Bobby Hollingsworth",
        "Otto R. Doll",
        "RussWill",
        "xhighj",
        "R3",
        "naterthegreater",
        "Neil Stevens",
        "Fischer",
        "cowprint",
        "KekPriestess of Kekistan",
        "john-okeefe",
        "Brian Woodruff",
        "Richard Mead",
        "Simon the Floppy Disk Whisperer",
        "Danzo & Delzo",
        "Lurksmore",
        "MacroPheliac",
        "ClarkP57",
        "deano186",
        "Johnnydollar2",
        "CTG",
        "local_Dave",
        "Mikkel Meinike",
        "SkibidiOhio67",
        "Darko Kernytsky",
        "Dstahlback",
        "Brad Lavis",
        "William Nichols II",
        "Juan M/Oldplay",
        "cckaiser",
        "Erik Blaire",
        "The Jake",
        "Ray Trautman",
        "Logan R.",
        "Spencer Siemer",
        "Randall McPherson",
        "Phil Allen",
        "Doug Devine",
        "Greg Saltis",
        "Chuck&Rose",
        "Tony Dip",
        "Leslie K Skidmore II",
        "Oddbrother",
        "Friedrich H. Boettger",
        "Peter K Evans",
        "Eric R Monson",
        "b1tpunk",
        "K. Gibson",
        "David Hover",
        "RWDraper",
        "Jason T",
        "Shelby Roth",
        "wlp3",
        "Alexander Akilov",
        "Shaunn Ersch",
        "Roger Austin",
        "Anton Schenker",
        "GuessEye",
        "WhiteWave",
        "\"Fuzzy\"",
        "Debbie",
        "David Rioux",
        "DaGr",
        "Mike Manfredi",
        "M. James",
        "Tony Dip",
        "DebugDave",
        "BMay.first",
        "Kenny B.",
        "Ryan Dunson",
        "Killer_Whale",
        "ChrisInVA26",
        "2DMP3",
        "Anonymous",
        "Iggy B.",
        "Jeff Carlton",
        "M. E.",
        "Andrew S.",
        "OAPPR",
        "Joseph Verkin",
        "Jeff",
        "nullman",
        "Shannon Riojas",
        "mcflym",
        "Terrence de Kat",
        "RussWill",
        "Ludwig",
        "Steven S.",
    };
    std::vector<std::string> shown_entries;
    // The drawn text has heading lines and blank lines around the names.
    // Check that layout, then collect the names from the name lines only.
    {
      std::vector<std::string> lines;
      std::string line;
      for (char c : shown) {
        if (c == '\n') {
          lines.push_back(line);
          line.clear();
        } else {
          line.push_back(c);
        }
      }
      lines.push_back(line);
      CHECK(lines.size() == 7);
      if (lines.size() == 7) {
        CHECK(lines[0] == "LCOS 1.0 Supporters");
        CHECK(lines[1].empty());
        CHECK(!lines[2].empty() && !lundukeabout::is_supporter_heading(lines[2]));
        CHECK(lines[3].empty());
        CHECK(lines[4] == "LCOS 1.1 Supporters");
        CHECK(lines[5].empty());
        CHECK(lines[6] == "\"Fuzzy\", Debbie, David Rioux, DaGr, Mike Manfredi, M. James, Tony Dip, DebugDave, BMay.first, Kenny B., Ryan Dunson, Killer_Whale, ChrisInVA26, 2DMP3, Anonymous, Iggy B., Jeff Carlton, M. E., Andrew S., OAPPR, Joseph Verkin, Jeff, nullman, Shannon Riojas, mcflym, Terrence de Kat, RussWill, Ludwig, Steven S.");
      }
      CHECK(shown == lundukeabout::builtin_supporters_display());
    }
    std::istringstream shown_lines(shown);
    std::string shown_line;
    while (std::getline(shown_lines, shown_line)) {
      if (shown_line.empty() || lundukeabout::is_supporter_heading(shown_line)) continue;
      std::string current;
      for (size_t i = 0; i < shown_line.size(); ++i) {
        if (i + 1 < shown_line.size() && shown_line[i] == ',' && shown_line[i + 1] == ' ') {
          shown_entries.push_back(current);
          current.clear();
          ++i;
          continue;
        }
        current.push_back(shown_line[i]);
      }
      shown_entries.push_back(current);
    }
    constexpr std::size_t kCount = 102;
    CHECK(shown_entries.size() == kCount);
    CHECK(shown_entries.size() >= 3);
    CHECK(shown_entries[0] == "\"Fuzzy\"");
    CHECK(shown_entries[1] == "Debbie");
    CHECK(shown_entries[2] == "Jon Darrow");
    CHECK(shown_entries[3] == "Steve Rockefeller");
    CHECK(shown_entries[13] == "pondo_hound");
    CHECK(shown_entries[14] == "Bobby Hollingsworth");
    CHECK(shown_entries[15] == "Otto R. Doll");
    CHECK(shown_entries[16] == "RussWill");
    CHECK(shown_entries[17] == "xhighj");
    CHECK(shown_entries[18] == "R3");
    CHECK(shown_entries[19] == "naterthegreater");
    CHECK(shown_entries[20] == "Neil Stevens");
    CHECK(shown_entries[21] == "Fischer");
    CHECK(shown_entries[22] == "cowprint");
    CHECK(shown_entries[23] == "KekPriestess of Kekistan");
    CHECK(shown_entries[24] == "john-okeefe");
    CHECK(shown_entries[25] == "Brian Woodruff");
    CHECK(shown_entries[26] == "Richard Mead");
    CHECK(shown_entries[27] == "Simon the Floppy Disk Whisperer");
    CHECK(shown_entries[28] == "Danzo & Delzo");
    CHECK(shown_entries[29] == "Lurksmore");
    CHECK(shown_entries[30] == "MacroPheliac");
    CHECK(shown_entries[31] == "ClarkP57");
    CHECK(shown_entries[32] == "deano186");
    CHECK(shown_entries[33] == "Johnnydollar2");
    CHECK(shown_entries[34] == "CTG");
    CHECK(shown_entries[35] == "local_Dave");
    CHECK(shown_entries[36] == "Mikkel Meinike");
    CHECK(shown_entries[37] == "SkibidiOhio67");
    CHECK(shown_entries[38] == "Darko Kernytsky");
    CHECK(shown_entries[39] == "Dstahlback");
    CHECK(shown_entries[40] == "Brad Lavis");
    CHECK(shown_entries[41] == "William Nichols II");
    CHECK(shown_entries[42] == "Juan M/Oldplay");
    CHECK(shown_entries[43] == "cckaiser");
    CHECK(shown_entries[44] == "Erik Blaire");
    CHECK(shown_entries[45] == "The Jake");
    CHECK(shown_entries[46] == "Ray Trautman");
    CHECK(shown_entries[47] == "Logan R.");
    CHECK(shown_entries[48] == "Spencer Siemer");
    CHECK(shown_entries[49] == "Randall McPherson");
    CHECK(shown_entries[50] == "Phil Allen");
    CHECK(shown_entries[51] == "Doug Devine");
    CHECK(shown_entries[52] == "Greg Saltis");
    CHECK(shown_entries[53] == "Chuck&Rose");
    CHECK(shown_entries[54] == "Tony Dip");
    CHECK(shown_entries[55] == "Leslie K Skidmore II");
    CHECK(shown_entries[56] == "Oddbrother");
    CHECK(shown_entries[57] == "Friedrich H. Boettger");
    CHECK(shown_entries[58] == "Peter K Evans");
    CHECK(shown_entries[59] == "Eric R Monson");
    CHECK(shown_entries[60] == "b1tpunk");
    CHECK(shown_entries[61] == "K. Gibson");
    CHECK(shown_entries[62] == "David Hover");
    CHECK(shown_entries[63] == "RWDraper");
    CHECK(shown_entries[64] == "Jason T");
    CHECK(shown_entries[65] == "Shelby Roth");
    CHECK(shown_entries[66] == "wlp3");
    CHECK(shown_entries[67] == "Alexander Akilov");
    CHECK(shown_entries[68] == "Shaunn Ersch");
    CHECK(shown_entries[69] == "Roger Austin");
    CHECK(shown_entries[70] == "Anton Schenker");
    CHECK(shown_entries[71] == "GuessEye");
    CHECK(shown_entries[72] == "WhiteWave");
    CHECK(shown_entries[73] == "\"Fuzzy\"");
    CHECK(shown_entries[73] == shown_entries[0]);
    CHECK(shown_entries[74] == "Debbie");
    CHECK(shown_entries[75] == "David Rioux");
    CHECK(shown_entries[76] == "DaGr");
    CHECK(shown_entries[77] == "Mike Manfredi");
    CHECK(shown_entries[78] == "M. James");
    CHECK(shown_entries[79] == "Tony Dip");
    CHECK(shown_entries[80] == "DebugDave");
    CHECK(shown_entries[81] == "BMay.first");
    CHECK(shown_entries[82] == "Kenny B.");
    CHECK(shown_entries[83] == "Ryan Dunson");
    CHECK(shown_entries[84] == "Killer_Whale");
    CHECK(shown_entries[85] == "ChrisInVA26");
    CHECK(shown_entries[86] == "2DMP3");
    CHECK(shown_entries[87] == "Anonymous");
    CHECK(shown_entries[88] == "Iggy B.");
    CHECK(shown_entries[89] == "Jeff Carlton");
    CHECK(shown_entries[90] == "M. E.");
    CHECK(shown_entries[91] == "Andrew S.");
    CHECK(shown_entries[92] == "OAPPR");
    CHECK(shown_entries[93] == "Joseph Verkin");
    CHECK(shown_entries[94] == "Jeff");
    CHECK(shown_entries[95] == "nullman");
    CHECK(shown_entries[96] == "Shannon Riojas");
    CHECK(shown_entries[97] == "mcflym");
    CHECK(shown_entries[98] == "Terrence de Kat");
    CHECK(shown_entries[99] == "RussWill");
    CHECK(shown_entries[100] == "Ludwig");
    CHECK(shown_entries[101] == "Steven S.");
    CHECK(shown_entries.back() == "Steven S.");
    CHECK(shown_entries[6] == "Mike Beasley");
    CHECK(shown_entries[7] == "Christian Inci");
    CHECK(shown_entries[8] == "Jack Beckman");
    CHECK(shown_entries[9] == "Jesse Buschhaus");
    CHECK(shown_entries[10] == "Bob Lorna");
    CHECK(shown_entries[11] == "Barble Bapkins");
    CHECK(shown_entries[12] == "AtrusBatleth");
    CHECK(shown_entries[36] == "Mikkel Meinike");
    CHECK(shown_entries[37] == "SkibidiOhio67");
    CHECK(shown_entries[38] == "Darko Kernytsky");
    CHECK(shown_entries == expected);
    CHECK(lundukeabout::join_supporter_entries(shown_entries) ==
          "\"Fuzzy\", Debbie, Jon Darrow, Steve Rockefeller, Steven P., Chris Hammond, "
          "Mike Beasley, Christian Inci, Jack Beckman, Jesse Buschhaus, Bob Lorna, "
          "Barble Bapkins, "
          "AtrusBatleth, "
          "pondo_hound, Bobby Hollingsworth, Otto R. Doll, RussWill, xhighj, R3, "
          "naterthegreater, Neil Stevens, Fischer, cowprint, "
          "KekPriestess of Kekistan, john-okeefe, Brian Woodruff, Richard Mead, "
          "Simon the Floppy Disk Whisperer, Danzo & Delzo, Lurksmore, MacroPheliac, ClarkP57, "
          "deano186, Johnnydollar2, CTG, local_Dave, Mikkel Meinike, SkibidiOhio67, "
          "Darko Kernytsky, "
          "Dstahlback, Brad Lavis, William Nichols II, Juan M/Oldplay, cckaiser, "
          "Erik Blaire, The Jake, "
          "Ray Trautman, Logan R., Spencer Siemer, Randall McPherson, Phil Allen, "
          "Doug Devine, Greg Saltis, Chuck&Rose, Tony Dip, Leslie K Skidmore II, "
          "Oddbrother, Friedrich H. Boettger, Peter K Evans, Eric R Monson, "
          "b1tpunk, K. Gibson, David Hover, RWDraper, Jason T, Shelby Roth, "
          "wlp3, Alexander Akilov, Shaunn Ersch, Roger Austin, Anton Schenker, "
          "GuessEye, WhiteWave, \"Fuzzy\", Debbie, David Rioux, DaGr, Mike Manfredi, M. James, Tony Dip, DebugDave, BMay.first, Kenny B., Ryan Dunson, Killer_Whale, ChrisInVA26, 2DMP3, Anonymous, Iggy B., Jeff Carlton, M. E., Andrew S., OAPPR, Joseph Verkin, Jeff, nullman, Shannon Riojas, mcflym, Terrence de Kat, RussWill, Ludwig, Steven S.");

    const int content_h = names->wrapped_content_height();
    const int view_h = names->get_allocated_height();
    const int view_w = names->get_allocated_width();
    std::cerr << "supporters content=" << content_h << " view=" << view_h
              << " width=" << view_w << " six_lines=" << names->lines_height(6)
              << " line=" << names->line_height() << "\n";
    CHECK(view_w >= 40);
    CHECK(content_h > 1);
    // The view is never taller than the six-line area 0.9.6-3 had. With the
    // installed 120px mark the list wraps to seven lines and crawls; this
    // test's generic icon leaves a wider row, where it still fits.
    CHECK(view_h <= names->lines_height(6));
    if (content_h > names->lines_height(6)) {
      CHECK(view_h == names->lines_height(6));
      CHECK(names->crawling());
    } else {
      CHECK(content_h <= view_h + 1);
      CHECK(!names->crawling());
    }
    // Same window as 0.9.6-3.
    CHECK(window.get_allocated_width() == 520);
    CHECK(window.get_allocated_height() == 360);
    // The whole list is in the accessible tree, not only the visible part.
    auto accessible = names->get_accessible();
    CHECK(accessible);
    if (accessible) {
      CHECK(accessible->get_name() == names->text());
      CHECK(accessible->get_role() == Atk::ROLE_LABEL);
    }
    int names_x = 0;
    int names_y = 0;
    const bool names_placed = names->translate_coordinates(window, 0, 0, names_x, names_y);
    CHECK(names_placed);
    CHECK(names_x >= 0);
    CHECK(names_y >= 0);
    CHECK(names_y + view_h <= window.get_allocated_height());
    CHECK(names_x + view_w <= window.get_allocated_width());

  }

  window.hide();
  drain();
}

// The header row beside the installed 120px mark is 520 - 2×12 margins - 120
// - 16 spacing wide. At that width the 24 names wrap past six lines, so the
// view holds six lines and crawls.
void test_supporters_credits_crawl() {
  Gtk::Window window;
  window.set_default_size(360, 200);
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  box.set_size_request(360, -1);
  box.set_halign(Gtk::ALIGN_START);
  box.set_valign(Gtk::ALIGN_START);
  lundukeabout::SupportersNamesView names;
  names.set_max_height(400);
  names.set_text(lundukeabout::join_supporter_entries(lundukeabout::builtin_supporter_entries()));
  box.pack_start(names, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  wait_for([&] {
    return names.get_allocated_width() >= 40 && names.get_allocated_height() > 1 &&
           names.wrapped_content_height() > 0;
  });
  const int content_h = names.wrapped_content_height();
  const int view_h = names.get_allocated_height();
  std::cerr << "credits content=" << content_h << " view=" << view_h
            << " width=" << names.get_allocated_width()
            << " six_lines=" << names.lines_height(6) << "\n";
  CHECK(names.get_allocated_width() == 360);
  CHECK(content_h > names.lines_height(6));
  CHECK(view_h == names.lines_height(6));
  CHECK(names.crawling());
  auto accessible = names.get_accessible();
  CHECK(accessible);
  if (accessible) {
    CHECK(accessible->get_name() == names.text());
    CHECK(accessible->get_role() == Atk::ROLE_LABEL);
  }
  // Iconified: no frame callback. Restored: it resumes.
  names.set_window_hidden(true);
  CHECK(!names.crawling());
  names.set_window_hidden(false);
  CHECK(names.crawling());
  // Unmapped: no frame callback.
  window.hide();
  drain();
  CHECK(!names.crawling());
  window.show();
  drain();
  CHECK(names.crawling());
  // gtk-enable-animations=false: still and top-aligned.
  auto settings = Gtk::Settings::get_default();
  settings->property_gtk_enable_animations() = false;
  drain();
  CHECK(!names.crawling());
  settings->property_gtk_enable_animations() = true;
  drain();
  CHECK(names.crawling());
  window.hide();
  drain();
}

bool label_shows_all(Gtk::Label& label) {
  if (label.get_ellipsize() != Pango::ELLIPSIZE_NONE) return false;
  if (!label.get_line_wrap()) return false;
  auto layout = label.get_layout();
  if (!layout) return false;
  if (layout->is_ellipsized()) return false;
  int text_w = 0;
  int text_h = 0;
  layout->get_pixel_size(text_w, text_h);
  if (label.get_allocated_width() < 8 || label.get_allocated_height() < 8) return false;
  if (text_w > label.get_allocated_width() + 1) return false;
  if (text_h > label.get_allocated_height() + 1) return false;
  return true;
}

void test_cpu_gpu_text_visible() {
  const std::string cpu =
      "CPU:  Intel(R) Xeon(R) Processor (4 cores, 4 threads)";
  const std::string gpu =
      "GPU:  Intel Corporation TigerLake-LP GT2 [Iris Xe Graphics]; "
      "Advanced Micro Devices, Inc. [AMD/ATI] Ellesmere "
      "[Radeon RX 470/480/570/570X/580/580X/590]";
  Gtk::Window window;
  window.set_default_size(520, 360);
  window.set_size_request(520, 360);
  Gtk::Box cols(Gtk::ORIENTATION_HORIZONTAL, 24);
  cols.set_margin_start(12);
  cols.set_margin_end(12);
  cols.set_margin_top(10);
  Gtk::Label os;
  lundukeabout::set_info_label(os, "OS Version:  LCOS 0.9");
  Gtk::Box right(Gtk::ORIENTATION_VERTICAL, 2);
  right.set_halign(Gtk::ALIGN_START);
  Gtk::Label cpu_label;
  Gtk::Label gpu_label;
  lundukeabout::set_wrapping_info_label(cpu_label, cpu);
  lundukeabout::set_wrapping_info_label(gpu_label, gpu);
  right.pack_start(cpu_label, Gtk::PACK_SHRINK);
  right.pack_start(gpu_label, Gtk::PACK_SHRINK);
  cols.pack_start(os, Gtk::PACK_EXPAND_WIDGET);
  cols.pack_start(right, Gtk::PACK_EXPAND_WIDGET);
  window.add(cols);
  window.show_all();
  drain();
  window.resize(520, 360);
  drain();

  CHECK(cpu_label.get_text().find("(4 cores, 4 threads)") != std::string::npos);
  CHECK(gpu_label.get_text().find("Ellesmere") != std::string::npos);
  CHECK(gpu_label.get_text().find("Iris Xe") != std::string::npos);
  CHECK(cpu_label.get_text().find('\n') == std::string::npos);
  CHECK(gpu_label.get_text().find('\n') != std::string::npos);
  CHECK(label_shows_all(cpu_label));
  CHECK(label_shows_all(gpu_label));
  CHECK(cpu_label.get_tooltip_text() == cpu);
  CHECK(gpu_label.get_tooltip_text() == gpu);
  int min_w = 0;
  int nat_w = 0;
  window.get_preferred_width(min_w, nat_w);
  CHECK(min_w <= 520);
  CHECK(window.get_allocated_width() <= 560);

  lundukeabout::MainWindow about;
  drain();
  bool saw_cpu = false;
  walk(about, [&](Gtk::Widget& widget) {
    auto* label = dynamic_cast<Gtk::Label*>(&widget);
    if (!label) return;
    const std::string text = label->get_text();
    if (text.rfind("CPU:", 0) != 0) return;
    saw_cpu = true;
    CHECK(label->get_ellipsize() == Pango::ELLIPSIZE_NONE);
    CHECK(label->get_line_wrap());
    CHECK(text.find("cores") != std::string::npos);
    CHECK(text.find("threads") != std::string::npos);
    CHECK(label_shows_all(*label));
  });
  CHECK(saw_cpu);
  int about_min_w = 0;
  int about_nat_w = 0;
  int about_min_h = 0;
  int about_nat_h = 0;
  about.get_preferred_width(about_min_w, about_nat_w);
  about.get_preferred_height(about_min_h, about_nat_h);
  CHECK(about_min_w <= 520);
  CHECK(about_min_h <= 360);
  CHECK(about.get_allocated_width() <= 560);

  window.hide();
  about.hide();
  drain();
}

void test_return_activates_row() {
  lundukeabout::AppEntry first = closable_entry("Keeper", 43);
  lundukeabout::AppEntry second = closable_entry("GhostWin", 44);
  Gtk::Window window;
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* row_a = Gtk::manage(new lundukeabout::AppRow(first));
  auto* row_b = Gtk::manage(new lundukeabout::AppRow(second));
  box.pack_start(*row_a, Gtk::PACK_SHRINK);
  box.pack_start(*row_b, Gtk::PACK_SHRINK);
  window.add(box);
  window.show_all();
  drain();
  row_a->grab_focus();
  drain();
  CHECK(row_a->is_focus());
  CHECK(row_a->get_tooltip_text().find("Shift+F10") != std::string::npos);
  CHECK(row_a->get_tooltip_text().find("Menu key") != std::string::npos);

  send_key(*row_b, GDK_KEY_Return, 0);
  drain();
  CHECK(!row_b->menu_posted());
  CHECK(!row_a->menu_posted());

  send_key(*row_a, GDK_KEY_Return, 0);
  drain();
  CHECK(row_a->menu_posted());
  CHECK(!row_b->menu_posted());
  window.hide();
  drain();

  Gtk::Window pad_window;
  Gtk::Box pad_box(Gtk::ORIENTATION_VERTICAL, 0);
  auto* pad = Gtk::manage(new lundukeabout::AppRow(first));
  pad_box.pack_start(*pad, Gtk::PACK_SHRINK);
  pad_window.add(pad_box);
  pad_window.show_all();
  drain();
  pad->grab_focus();
  drain();
  send_key(*pad, GDK_KEY_KP_Enter, 0);
  drain();
  CHECK(pad->menu_posted());
  pad_window.hide();
  drain();
}

lundukeabout::AppEntry named_app(const std::string& name, pid_t pid, long rss) {
  lundukeabout::AppEntry entry = closable_entry(name, pid);
  entry.rss_kb = rss;
  entry.rss_known = true;
  return entry;
}

std::vector<std::string> row_names(const std::vector<lundukeabout::AppRow*>& rows) {
  std::vector<std::string> names;
  names.reserve(rows.size());
  for (auto* row : rows) names.push_back(row->entry().name);
  return names;
}

void refuse_force_close(lundukeabout::AppRow& row, int& hits) {
  const int before = hits;
  CHECK(!row.force_close_available());
  CHECK(row.get_can_focus());
  row.grab_focus();
  drain();
  CHECK(row.is_focus());
  send_button(row, 3);
  drain();
  CHECK(row.is_focus());
  CHECK(hits == before);
  CHECK(!row.force_close_available());
  CHECK(!row.force_close_item_sensitive());
  CHECK(row.get_tooltip_text().find("Force Close") == std::string::npos);
  row.activate_force_close_item();
  drain();
  CHECK(hits == before);
  row.dismiss_menu();
  drain();

  send_key(row, GDK_KEY_Menu, 0);
  drain();
  CHECK(hits == before);
  CHECK(!row.force_close_item_sensitive());
  row.activate_force_close_item();
  CHECK(hits == before);
  row.dismiss_menu();
  drain();

  send_key(row, GDK_KEY_F10, GDK_SHIFT_MASK);
  drain();
  CHECK(hits == before);
  CHECK(!row.force_close_item_sensitive());
  row.activate_force_close_item();
  CHECK(hits == before);
  row.dismiss_menu();
  drain();

  send_key(row, GDK_KEY_Return, 0);
  drain();
  CHECK(hits == before);
  CHECK(!row.force_close_item_sensitive());
  row.activate_force_close_item();
  CHECK(hits == before);
  row.dismiss_menu();
  drain();
}

void test_lcos_system_row() {
  lundukeabout::MainWindow window;
  drain();
  std::vector<lundukeabout::AppEntry> apps;
  apps.push_back(named_app("Mango", 11, 50));
  apps.push_back(named_app("Alpha", 10, 100));
  apps.push_back(named_app("Zebra", 12, 10));
  lundukeabout::AppEntry system;
  system.name = "LCOS System";
  system.tooltip = "LCOS System";
  system.rss_kb = 1;
  system.rss_known = true;
  system.lcos_system = true;
  system.protected_app = true;
  system.protect_reason = "LCOS System";
  window.replace_listed_apps(apps, system);
  drain();

  Gtk::Box* list = find_list_box(window);
  CHECK(list != nullptr);
  auto rows = rows_in_list(window);
  CHECK(rows.size() == 4);
  if (rows.size() == 4) {
    CHECK(row_names(rows) == std::vector<std::string>({"Alpha", "Mango", "Zebra", "LCOS System"}));
    CHECK(inside_list_box(*rows.back()));
    CHECK(inside_scrolled(*rows.back()));
  }
  int outside = 0;
  walk(window, [&](Gtk::Widget& widget) {
    if (dynamic_cast<lundukeabout::AppRow*>(&widget) && !inside_list_box(widget)) ++outside;
  });
  CHECK(outside == 0);

  window.set_app_sort(lundukeabout::AppSortColumn::Name, lundukeabout::AppSortDirection::Ascending);
  drain();
  CHECK(row_names(rows_in_list(window)) ==
        std::vector<std::string>({"Alpha", "Mango", "Zebra", "LCOS System"}));

  window.set_app_sort(lundukeabout::AppSortColumn::Name, lundukeabout::AppSortDirection::Descending);
  drain();
  CHECK(row_names(rows_in_list(window)) ==
        std::vector<std::string>({"Zebra", "Mango", "Alpha", "LCOS System"}));

  window.set_app_sort(lundukeabout::AppSortColumn::Ram, lundukeabout::AppSortDirection::Ascending);
  drain();
  CHECK(row_names(rows_in_list(window)) ==
        std::vector<std::string>({"Zebra", "Mango", "Alpha", "LCOS System"}));

  window.set_app_sort(lundukeabout::AppSortColumn::Ram, lundukeabout::AppSortDirection::Descending);
  drain();
  CHECK(row_names(rows_in_list(window)) ==
        std::vector<std::string>({"Alpha", "Mango", "Zebra", "LCOS System"}));

  // RAM refresh: largest LCOS System figure, then the smallest. The row
  // stays last even when the list is ordered by RAM.
  window.set_row_rss("LCOS System", 999999, true);
  drain();
  CHECK(row_names(rows_in_list(window)).back() == "LCOS System");
  window.set_app_sort(lundukeabout::AppSortColumn::Ram, lundukeabout::AppSortDirection::Descending);
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(names == std::vector<std::string>({"Alpha", "Mango", "Zebra", "LCOS System"}));
    CHECK(names.back() == "LCOS System");
  }
  window.set_row_rss("LCOS System", 0, true);
  drain();
  CHECK(row_names(rows_in_list(window)).back() == "LCOS System");
  window.set_app_sort(lundukeabout::AppSortColumn::Ram, lundukeabout::AppSortDirection::Ascending);
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(names == std::vector<std::string>({"Zebra", "Mango", "Alpha", "LCOS System"}));
    CHECK(names.back() == "LCOS System");
  }

  rows = rows_in_list(window);
  lundukeabout::AppRow* system_row = nullptr;
  lundukeabout::AppRow* alpha = nullptr;
  for (auto* row : rows) {
    if (row->entry().name == "LCOS System") system_row = row;
    if (row->entry().name == "Alpha") alpha = row;
  }
  CHECK(system_row != nullptr);
  CHECK(alpha != nullptr);
  if (system_row && alpha && rows.size() >= 2) {
    alpha->grab_focus();
    drain();
    CHECK(alpha->is_focus());
    g_signal_emit_by_name(window.gobj(), "move-focus", GTK_DIR_TAB_FORWARD);
    drain();
    bool reached_system = system_row->is_focus();
    for (int i = 0; i < 6 && !reached_system; ++i) {
      g_signal_emit_by_name(window.gobj(), "move-focus", GTK_DIR_TAB_FORWARD);
      drain();
      reached_system = system_row->is_focus();
    }
    CHECK(reached_system);
    CHECK(system_row->is_focus());
    g_signal_emit_by_name(window.gobj(), "move-focus", GTK_DIR_TAB_BACKWARD);
    drain();
    CHECK(!system_row->is_focus());

    int hits = 0;
    system_row->set_force_close_handler([&](const lundukeabout::AppEntry&) { ++hits; });
    refuse_force_close(*system_row, hits);

    int app_hits = 0;
    alpha->set_force_close_handler([&](const lundukeabout::AppEntry&) { ++app_hits; });
    alpha->grab_focus();
    drain();
    send_key(*alpha, GDK_KEY_Return, 0);
    drain();
    CHECK(alpha->menu_posted());
    CHECK(alpha->force_close_available());
    CHECK(alpha->force_close_item_sensitive());
    alpha->activate_force_close_item();
    CHECK(app_hits == 1);
    alpha->dismiss_menu();
  }

  window.hide();
  drain();
}

void test_scrollbar_thumb() {
  lundukeabout::MainWindow styled;
  drain();
  Gtk::Window window;
  window.set_default_size(220, 90);
  Gtk::ScrolledWindow scroll;
  scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_ALWAYS);
  scroll.set_overlay_scrolling(false);
  scroll.get_style_context()->add_class("platinum-scroll");
  scroll.set_hexpand(true);
  scroll.set_vexpand(true);
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  for (int i = 0; i < 30; ++i) {
    auto* label = Gtk::manage(new Gtk::Label("Application row " + std::to_string(i)));
    label->set_size_request(-1, 22);
    box.pack_start(*label, Gtk::PACK_SHRINK);
  }
  scroll.add(box);
  window.add(scroll);
  window.show_all();
  drain();
  window.resize(220, 90);
  drain();

  Gtk::Scrollbar* bar = scroll.get_vscrollbar();
  if (!bar) std::cerr << "vscrollbar is null\n";
  CHECK(bar != nullptr);
  if (bar) bar->get_style_context()->add_class("platinum-scroll");
  drain();
  CHECK(scroll.get_style_context()->has_class("platinum-scroll"));
  if (!bar) {
    window.hide();
    styled.hide();
    drain();
    return;
  }
  CHECK(bar->get_style_context()->has_class("platinum-scroll"));
  wait_for([&] { return bar->get_allocated_width() >= 14; });
  const int width = bar->get_allocated_width();
  const int height = bar->get_allocated_height();
  if (width < 14) std::cerr << "scrollbar width " << width << "\n";
  CHECK(width >= 14);
  CHECK(height > 20);

  int origin_x = 0;
  int origin_y = 0;
  const bool placed = bar->translate_coordinates(window, 0, 0, origin_x, origin_y);
  CHECK(placed);
  int blue = 0;
  int sampled = 0;
  if (placed && window.get_window() && width > 0 && height > 0) {
    settle_draw(*bar);
    Glib::RefPtr<Gdk::Pixbuf> pix;
    try {
      pix = Gdk::Pixbuf::create(window.get_window(), origin_x, origin_y, width, height);
    } catch (const Glib::Error& err) {
      std::cerr << "scrollbar capture: " << err.what() << "\n";
    }
    if (pix && pix->get_n_channels() >= 3) {
      const int n = pix->get_n_channels();
      const int stride = pix->get_rowstride();
      const guint8* pixels = pix->get_pixels();
      for (int y = 0; y < pix->get_height(); ++y) {
        for (int x = 0; x < pix->get_width(); ++x) {
          const guint8* p = pixels + y * stride + x * n;
          ++sampled;
          const int r = p[0];
          const int g = p[1];
          const int b = p[2];
          if (b > 150 && b > r + 30 && b > g + 20 && r < 160) ++blue;
        }
      }
    }
  }
  if (blue < 20) {
    std::cerr << "scrollbar blue pixels " << blue << " of " << sampled << " width " << width
              << "\n";
  }
  CHECK(blue >= 20);

  window.hide();
  styled.hide();
  drain();
}

struct ScreenBox {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

bool gdk_box(GdkWindow* window, ScreenBox& box) {
  if (!window) return false;
  gdk_window_get_origin(window, &box.x, &box.y);
  box.w = gdk_window_get_width(window);
  box.h = gdk_window_get_height(window);
  return box.w > 0 && box.h > 0;
}

bool menu_screen_box(ScreenBox& box) {
  GtkWidget* grabbed = gtk_grab_get_current();
  for (int i = 0; grabbed && !GTK_IS_MENU(grabbed) && i < 8; ++i) {
    grabbed = gtk_widget_get_parent(grabbed);
  }
  if (!grabbed) return false;
  return gdk_box(gtk_widget_get_window(grabbed), box);
}

// Round 15 A-2: after a popdown, let the X server answer the ungrab and the
// focus changes before the next popup. Under load those replies arrive late
// and used to cancel the next menu (it popped up, then was deactivated).
void settle_x() {
  GdkDisplay* display = gdk_display_get_default();
  if (display) gdk_display_sync(display);
  drain();
  // Quiet for 100 ms in a row, or give up after the usual deadline.
  gint64 quiet_since = g_get_monotonic_time();
  wait_for([&] {
    if (display) gdk_display_sync(display);
    if (gtk_events_pending()) {
      quiet_since = g_get_monotonic_time();
      return false;
    }
    return g_get_monotonic_time() - quiet_since >= 100000;
  });
}

void assert_menu_on_row(lundukeabout::AppRow& row, const char* how) {
  drain();
  ScreenBox row_box;
  ScreenBox menu;
  auto window = row.get_window();
  CHECK(static_cast<bool>(window));
  if (!window) return;
  CHECK(gdk_box(window->gobj(), row_box));
  const bool got = wait_for([&] { return menu_screen_box(menu); });
  if (!got) std::cerr << how << ": Force Close menu has no window\n";
  CHECK(got);
  if (!got) return;
  const int limit = row_box.h + 16;
  const bool below = std::abs(menu.y - (row_box.y + row_box.h)) <= limit;
  const bool above = std::abs((menu.y + menu.h) - row_box.y) <= limit;
  if ((!below && !above) || std::abs(menu.x - row_box.x) > 64) {
    std::cerr << how << " menu " << menu.x << "," << menu.y << " " << menu.w << "x" << menu.h
              << " row " << row_box.x << "," << row_box.y << " " << row_box.w << "x" << row_box.h
              << "\n";
  }
  CHECK(below || above);
  CHECK(std::abs(menu.x - row_box.x) <= 64);
  row.dismiss_menu();
  settle_x();
}

void test_menu_tracks_scrolled_row() {
  Gtk::Window window;
  window.set_default_size(440, 200);
  Gtk::ScrolledWindow scroll;
  scroll.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_ALWAYS);
  scroll.set_size_request(420, 150);
  Gtk::Box box(Gtk::ORIENTATION_VERTICAL, 0);
  std::vector<lundukeabout::AppRow*> rows;
  for (int i = 0; i < 12; ++i) {
    auto* row = Gtk::manage(new lundukeabout::AppRow(closable_entry("Row " + std::to_string(i), 300 + i)));
    box.pack_start(*row, Gtk::PACK_SHRINK);
    rows.push_back(row);
  }
  scroll.add(box);
  window.add(scroll);
  window.show_all();
  drain();
  window.resize(440, 200);
  drain();

  auto run_at = [&](int index, int scroll_to, const char* how, const std::function<void(lundukeabout::AppRow&)>& send) {
    auto adj = scroll.get_vadjustment();
    CHECK(adj);
    if (!adj) return;
    const double page = adj->get_page_size();
    const double upper = adj->get_upper();
    double value = scroll_to;
    const double max_value = std::max(0.0, upper - page);
    if (value < 0) value = 0;
    if (value > max_value) value = max_value;
    adj->set_value(value);
    drain();
    rows[index]->grab_focus();
    drain();
    CHECK(rows[index]->is_focus());
    send(*rows[index]);
    assert_menu_on_row(*rows[index], how);
  };

  run_at(3, 0, "return-top", [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_Return, 0); });
  run_at(3, 0, "menu-top", [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_Menu, 0); });
  run_at(3, 0, "shift-f10-top",
         [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_F10, GDK_SHIFT_MASK); });
  run_at(3, 0, "button-top", [](lundukeabout::AppRow& row) { send_button(row, 3); });

  const int scrolled_y = rows[8]->get_allocation().get_y();
  CHECK(scrolled_y > rows[3]->get_allocation().get_height());
  run_at(8, scrolled_y, "return-scrolled",
         [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_Return, 0); });
  run_at(8, scrolled_y, "menu-scrolled",
         [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_Menu, 0); });
  run_at(8, scrolled_y, "shift-f10-scrolled",
         [](lundukeabout::AppRow& row) { send_key(row, GDK_KEY_F10, GDK_SHIFT_MASK); });
  run_at(8, std::max(0, scrolled_y - 30), "button-scrolled",
         [](lundukeabout::AppRow& row) { send_button(row, 3); });

  window.hide();
  drain();
}

bool boxes_overlap(double ax, double ay, double aw, double ah, double bx, double by, double bw,
                   double bh) {
  if (aw <= 0.5 || ah <= 0.5 || bw <= 0.5 || bh <= 0.5) return false;
  return ax < bx + bw - 0.5 && ax + aw > bx + 0.5 && ay < by + bh - 0.5 && ay + ah > by + 0.5;
}

void test_ram_caption_geometry() {
  const double widths[] = {220.0, 496.0};
  const double fracs[] = {0.0, 0.05, 0.5, 0.9, 0.96, 0.987, 0.997, 1.0};
  const double text_ws[] = {40.0, 90.0, 140.0, 220.0, 400.0};
  const double text_hs[] = {11.0, 16.0, 28.0, 48.0};
  for (double width : widths) {
    for (double frac : fracs) {
      for (double tw : text_ws) {
        for (double th : text_hs) {
          const bool show_free = frac < 0.999;
          const auto layout = lundukeabout::layout_memory_captions(width, 22.0, frac, show_free, tw,
                                                                   th, tw * 0.8, th);
          if (layout.free.visible) {
            const bool on_blue =
                boxes_overlap(layout.free.x, layout.free.y, layout.free.w, layout.free.h,
                              layout.bar_x, layout.bar_y, layout.blue_w, layout.bar_h);
            if (on_blue) {
              std::cerr << "free caption on blue fill frac=" << frac << " text=" << tw << "x" << th
                        << " bar=" << width << "\n";
            }
            CHECK(!on_blue);
          }
          const double light_w = std::max(0.0, layout.bar_w - layout.blue_w);
          if (layout.used.visible && light_w > 0.5) {
            const bool on_light =
                boxes_overlap(layout.used.x, layout.used.y, layout.used.w, layout.used.h,
                              layout.bar_x + layout.blue_w, layout.bar_y, light_w, layout.bar_h);
            if (on_light) {
              std::cerr << "used caption on light fill frac=" << frac << " text=" << tw << "x" << th
                        << " bar=" << width << "\n";
            }
            CHECK(!on_light);
          }
          if (layout.used.visible && layout.free.visible) {
            CHECK(!boxes_overlap(layout.used.x, layout.used.y, layout.used.w, layout.used.h,
                                 layout.free.x, layout.free.y, layout.free.w, layout.free.h));
          }
        }
      }
    }
  }

  lundukeabout::MemoryBar bar;
  bar.set_memory(15500L * 1024L, 15600L * 1024L, "15.5 GB", "50 MB");
  Gtk::Window host;
  host.set_default_size(520, 80);
  host.add(bar);
  host.show_all();
  drain();
  host.resize(520, 80);
  drain();
  const auto laid = bar.layout_at(496, 22);
  CHECK(laid.free.visible);
  CHECK(!boxes_overlap(laid.free.x, laid.free.y, laid.free.w, laid.free.h, laid.bar_x, laid.bar_y,
                       laid.blue_w, laid.bar_h));
  CHECK(laid.free.below || laid.free.x >= laid.bar_x + laid.blue_w - 0.5);
  host.hide();
  drain();
}

void test_sort_headers_and_system_row() {
  lundukeabout::MainWindow window;
  drain();
  window.resize(520, 360);
  drain();
  std::vector<lundukeabout::AppEntry> apps;
  apps.push_back(named_app("Mango", 11, 50));
  apps.push_back(named_app("Alpha", 10, 100));
  apps.push_back(named_app("Zebra", 12, 10));
  for (int i = 0; i < 8; ++i) {
    apps.push_back(named_app("Extra " + std::to_string(i), 40 + i, 20 + i));
  }
  lundukeabout::AppEntry system;
  system.name = "LCOS System";
  system.tooltip = "LCOS System";
  system.rss_kb = 5;
  system.rss_known = true;
  system.lcos_system = true;
  system.protected_app = true;
  system.protect_reason = "LCOS System";
  window.replace_listed_apps(apps, system);
  drain();

  auto rows = rows_in_list(window);
  CHECK(rows.size() == apps.size() + 1);
  if (!rows.empty()) {
    CHECK(rows.back()->entry().name == "LCOS System");
    CHECK(rows.back()->entry().lcos_system);
  }

  Gtk::ScrolledWindow* scroll = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    if (scroll) return;
    if (auto* candidate = dynamic_cast<Gtk::ScrolledWindow*>(&widget)) {
      if (candidate->get_style_context()->has_class("platinum-scroll")) scroll = candidate;
    }
  });
  CHECK(scroll != nullptr);
  if (scroll && scroll->get_vadjustment() && !rows.empty()) {
    scroll->get_vadjustment()->set_value(0);
    drain();
    const int last_y = rows.back()->get_allocation().get_y();
    const double page = scroll->get_vadjustment()->get_page_size();
    // With a full list the system row is below the fold at 520x360, which is
    // the state in the round 7 screenshot. It is still the last child.
    if (last_y > page) {
      CHECK(rows.back()->get_allocation().get_y() + 1 > page);
    }
    CHECK(rows_in_list(window).back()->entry().name == "LCOS System");
  }

  Gtk::Button* name_button = nullptr;
  Gtk::Button* ram_button = nullptr;
  walk(window, [&](Gtk::Widget& widget) {
    auto* button = dynamic_cast<Gtk::Button*>(&widget);
    if (!button) return;
    if (button->get_style_context()->has_class("app-sort-name")) name_button = button;
    if (button->get_style_context()->has_class("app-sort-ram")) ram_button = button;
  });
  CHECK(name_button != nullptr);
  CHECK(ram_button != nullptr);
  if (!name_button || !ram_button) {
    window.hide();
    drain();
    return;
  }
  CHECK(ram_button->get_label().find("RAM Used") != std::string::npos);
  CHECK(ram_button->get_label().find("\u25BC") != std::string::npos);

  name_button->clicked();
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(!names.empty());
    if (!names.empty()) CHECK(names.back() == "LCOS System");
    CHECK(name_button->get_label().find("\u25B2") != std::string::npos);
    std::vector<std::string> apps_only = names;
    if (!apps_only.empty()) apps_only.pop_back();
    std::vector<std::string> sorted = apps_only;
    std::sort(sorted.begin(), sorted.end());
    CHECK(apps_only == sorted);
  }
  name_button->clicked();
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(!names.empty() && names.back() == "LCOS System");
    CHECK(name_button->get_label().find("\u25BC") != std::string::npos);
    if (names.size() >= 3) CHECK(names[0] >= names[1]);
  }
  ram_button->clicked();
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(!names.empty() && names.back() == "LCOS System");
    CHECK(ram_button->get_label().find("\u25BC") != std::string::npos);
    CHECK(names.front() == "Alpha");
  }
  ram_button->clicked();
  drain();
  {
    const auto names = row_names(rows_in_list(window));
    CHECK(names.back() == "LCOS System");
    CHECK(ram_button->get_label().find("\u25B2") != std::string::npos);
  }

  window.hide();
  drain();
}

void test_gio_desktop_names() {
  const std::string dir = LUNDUKE_ABOUT_FIXTURE_DIR;
  CHECK(!dir.empty());
  auto paint = Gio::DesktopAppInfo::create_from_filename(dir + "/org.lunduke.LundukePaint.desktop");
  CHECK(static_cast<bool>(paint));
  if (!paint) return;
  CHECK(std::string(paint->get_name()) == "Lunduke Paint");
  CHECK(std::string(paint->get_startup_wm_class()) == "lunduke-paint");
  lundukeabout::DesktopAppRecord rec;
  rec.id = "org.lunduke.LundukePaint.desktop";
  rec.name = paint->get_name();
  rec.startup_wm_class = paint->get_startup_wm_class();
  if (auto icon = paint->get_icon()) {
    if (auto themed = Glib::RefPtr<Gio::ThemedIcon>::cast_dynamic(icon)) {
      const auto names = themed->get_names();
      for (const auto& name : names) {
        rec.icon = name;
        break;
      }
    }
  }
  lundukeabout::WindowFact window;
  window.res_class = "Lunduke-paint";
  window.res_name = "lunduke-paint";
  window.comm = "lunduke-paint";
  std::string icon;
  CHECK(lundukeabout::display_name_for_window(window, {rec}, &icon) == "Lunduke Paint");

  auto terminal = Gio::DesktopAppInfo::create_from_filename(dir + "/xfce4-terminal.desktop");
  CHECK(static_cast<bool>(terminal));
  if (!terminal) return;
  CHECK(std::string(terminal->get_name()) == "Terminal");
  CHECK(std::string(terminal->get_startup_wm_class()) == "Xfce4-terminal");
  lundukeabout::DesktopAppRecord term;
  term.id = "xfce4-terminal.desktop";
  term.name = terminal->get_name();
  term.startup_wm_class = terminal->get_startup_wm_class();
  lundukeabout::WindowFact term_win;
  term_win.res_class = "Xfce4-terminal";
  term_win.res_name = "xfce4-terminal";
  term_win.comm = "xfce4-terminal";
  CHECK(lundukeabout::display_name_for_window(term_win, {term}, nullptr) == "Terminal");
  const auto prompt =
      lundukeabout::force_close_prompt("Terminal", "xfce4-terminal", 42, "Xfce4-terminal", true);
  CHECK(prompt.primary == "Force Close \"Terminal\"?");
  CHECK(prompt.secondary.find("quit Terminal immediately") != std::string::npos);
  CHECK(prompt.secondary.find("command xfce4-terminal") != std::string::npos);
}

void test_proc_scan_cost() {
  lundukeabout::reset_proc_scan_stats();
  lundukeabout::AppListRefresh refresh(static_cast<pid_t>(::getpid()));
  int guard = 0;
  while (refresh.step()) {
    if (++guard > 200000) break;
  }
  CHECK(guard < 200000);
  const auto stats = lundukeabout::proc_scan_stats();
  std::cout << "proc-scan pids=" << stats.pids_seen << " stat=" << stats.stat_reads
            << " status=" << stats.status_reads << " smaps=" << stats.smaps_reads
            << " reuse=" << stats.cache_reuses << " skip_uid=" << stats.pids_skipped_uid
            << " rollup=" << stats.rollup_targets << "\n";
  CHECK(stats.status_reads == 0);
  CHECK(stats.pids_seen > 0);
  CHECK(stats.smaps_reads <= stats.stat_reads);
  if (stats.pids_seen >= 8) CHECK(stats.smaps_reads < stats.pids_seen);

  lundukeabout::AppListRefresh again(static_cast<pid_t>(::getpid()));
  guard = 0;
  while (again.step()) {
    if (++guard > 200000) break;
  }
  const auto second = lundukeabout::proc_scan_stats();
  std::cout << "proc-scan-2 pids=" << second.pids_seen << " stat=" << second.stat_reads
            << " status=" << second.status_reads << " smaps=" << second.smaps_reads
            << " reuse=" << second.cache_reuses << " rollup=" << second.rollup_targets << "\n";
  CHECK(second.status_reads == 0);
}

}  // namespace

// A-1 (round 11): with GTK_THEME=Adwaita:dark the window notices the dark
// theme and the list rows and RAM bar switch to the dark palette.
static int check_dark_theme() {
  const char* theme = g_getenv("GTK_THEME");
  if (theme == nullptr || std::string(theme).find(":dark") == std::string::npos) return 0;
  lundukeabout::MainWindow window;
  window.show_all();
  for (int i = 0; i < 20 && Gtk::Main::events_pending(); ++i) Gtk::Main::iteration(false);
  if (!window.theme_dark() || !lundukeabout::AppRow::dark_theme()) {
    std::cerr << "A-1: dark theme not detected\n";
    return 1;
  }
  std::cout << "A-1: dark theme detected; list and RAM bar use the dark palette\n";
  return 0;
}

// Round 12 (A-2): a row standing for two windows shows both titles under
// its name; a single window whose title repeats the name shows nothing.
void test_row_window_titles() {
  lundukeabout::AppEntry entry;
  entry.name = "Two";
  entry.pid = 71178;
  entry.rss_known = true;
  entry.window_count = 2;
  entry.window_titles = {"Unsaved Letter", "Tax Spreadsheet"};
  auto* row = Gtk::manage(new lundukeabout::AppRow(entry));
  CHECK(row->titles_label().get_visible());
  CHECK(row->titles_label().get_text() == "2 windows: Unsaved Letter \u00b7 Tax Spreadsheet");
  CHECK(row->get_tooltip_text().find("Tax Spreadsheet") != Glib::ustring::npos);
  lundukeabout::AppEntry plain;
  plain.name = "Terminal";
  plain.pid = 42;
  plain.window_count = 1;
  plain.window_titles = {"Terminal"};
  auto* row2 = Gtk::manage(new lundukeabout::AppRow(plain));
  CHECK(!row2->titles_label().get_visible());
  delete row;
  delete row2;
}

int main(int argc, char** argv) {
  if (!gtk_init_check(&argc, &argv)) {
    std::cerr << "Needs X11\n";
    return 1;
  }
  Gtk::Main::init_gtkmm_internals();
  if (g_getenv("ABOUT_UI_DARK_ONLY") != nullptr) {
    const int rc = check_dark_theme();
    if (g_getenv("GTK_THEME") == nullptr) return 1;
    return rc;
  }
  test_info_label();
  test_menu_key();
  test_click_and_keys_agree();
  test_unclosable_tooltip();
  test_distinguish_column();
  test_row_focus_visible();
  test_window_layout();
  test_lcos_system_row();
  test_cpu_gpu_text_visible();
  test_supporters_credits_crawl();
  test_return_activates_row();
  test_scrollbar_thumb();
  test_menu_tracks_scrolled_row();
  test_ram_caption_geometry();
  test_sort_headers_and_system_row();
  test_gio_desktop_names();
  test_proc_scan_cost();
  test_row_window_titles();
  if (g_failures != 0) {
    std::cerr << g_failures << " failure(s)\n";
    return 1;
  }
  std::cout << "ok\n";
  return 0;
}
