#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string_view>
#include "aspect_ratio.h"

namespace bbr {
// Popup scripts use a separate native object list; the underlying screen and
// its selection remain alive until the actual non-modal screen changes.
inline bool IsModalUiScript(std::string_view name) {
  return name.starts_with("Popups\\");
}
inline uint32_t NextSpinnerChoice(uint32_t index, uint32_t count) {
  return count > 1 && index < count - 1 ? index + 1 : 0;
}
// One mouse-originated native Right event may wrap its specific Settings row.
// Keyboard/controller Right events and unrelated widgets keep native limits.
struct SpinnerClickCycle {
  uint32_t object = 0;
  void Arm(uint32_t target) { object = target; }
  bool Take(uint32_t target) {
    if (!target || target != object) return false;
    object = 0; return true;
  }
  void Clear() { object = 0; }
};
struct MenuPoint { float x=0,y=0; bool valid=false; };
// MouseEvent coordinates and client dimensions are both physical pixels.
// The guest draws a centred 640x480 UI spanning the full height of its output.
// visible_aspect is the shape of the picture on screen: 16:9 normally, 4:3 for
// the cropped/native 4:3 modes. The UI is centred and height-scaled in each.
inline MenuPoint ToMenuPoint(float x,float y,float width,float height,float visible_aspect=16.f/9.f) {
  const ContentBox box=FitContent(width,height,visible_aspect);
  if(box.width<=0 || box.height<=0) return {};
  const float scale=box.height/720.f;
  if(x<box.left || y<box.top || x>=box.left+box.width || y>=box.top+box.height) return {};
  return {(x-width*.5f)/(1.5f*scale)+320.f,(y-box.top)/(1.5f*scale),true};
}
struct MenuMouseEvent { MenuPoint point; bool dirty=false,click=false; };
inline std::atomic<bool> mouse_menu_active{false};
// Set by the guest UI frame: a message box or the Visualiser is on a gameplay
// screen, so a left click there presses its buttons instead of acting as A.
inline std::atomic<bool> mouse_menu_over_gameplay{false};
inline std::mutex menu_mouse_mutex;
inline MenuMouseEvent menu_mouse_event;
inline int menu_wheel_delta=0;
inline void PublishMenuWheel(int delta) {
  std::lock_guard lock(menu_mouse_mutex);
  menu_wheel_delta=int(std::clamp(int64_t(menu_wheel_delta)+delta,int64_t(-360),int64_t(360)));
}
inline int TakeMenuWheel() {
  std::lock_guard lock(menu_mouse_mutex);
  const int delta=menu_wheel_delta;menu_wheel_delta=0;return delta;
}
// A wheel notch is a single native menu action, never a held D-pad button.
// Limit high-resolution/fast-wheel bursts and discard old inertial movement.
struct SongWheel {
  int remainder=0,steps=0;
  int64_t next_ms=0,expires_ms=0;
  void Add(int delta,int64_t now) {
    if(!delta) return;
    if(now>expires_ms || (steps && ((steps>0)!=(delta>0)))) {steps=0;remainder=0;}
    remainder+=std::clamp(delta,-360,360);
    steps=std::clamp(steps+remainder/120,-3,3);remainder%=120;
    expires_ms=now+450;
  }
  int Next(int64_t now) {
    if(now>expires_ms) {steps=0;remainder=0;}
    if(!steps || now<next_ms) return 0;
    const int direction=steps>0?1:-1;steps-=direction;next_ms=now+150;
    return direction;
  }
};
// The first row a song list shows (its scroll position), as close to `want` as
// the list allows: the highlighted row `selected` stays on screen and the list
// never scrolls past either end. `visible` is how many whole rows fit.
inline int SongListTop(int count,int visible,int selected,int want) {
  if(count<=0 || visible<=0) return 0;
  selected=std::clamp(selected,0,count-1);
  const int lowest=std::max(0,selected-visible+1);
  const int highest=std::min(selected,std::max(0,count-visible));
  return std::clamp(want,lowest,highest);
}
// Choose Song's scroll zones: the pointer resting over the title and the first
// row scrolls the list up, over the lower half of the last whole row down to
// the Rating boxes scrolls it down; the rows between only highlight. Given in
// 1280x720 picture pixels (up x 260-1025, y 45-140; down x 260-1010,
// y 415-505), converted to menu units: x = px / 1.5 - 320 / 3, y = py / 1.5.
struct MenuZone { float left,top,right,bottom; };
constexpr MenuZone MenuZoneFrom720p(float left,float top,float right,float bottom) {
  return {left/1.5f-320.f/3.f,top/1.5f,right/1.5f-320.f/3.f,bottom/1.5f};
}
inline int SongScrollZone(MenuPoint p) {
  constexpr MenuZone up=MenuZoneFrom720p(260,45,1025,140);
  constexpr MenuZone down=MenuZoneFrom720p(260,415,1010,505);
  if(!p.valid) return 0;
  auto in=[&](const MenuZone& z){return p.x>=z.left && p.x<z.right && p.y>=z.top && p.y<z.bottom;};
  return in(up)?-1:in(down)?1:0;
}
inline void PublishMenuMouse(MenuPoint point,bool click) {
  std::lock_guard lock(menu_mouse_mutex);
  menu_mouse_event={point,true,click || menu_mouse_event.click};
}
inline MenuMouseEvent TakeMenuMouse() {
  std::lock_guard lock(menu_mouse_mutex);
  auto event=menu_mouse_event; menu_mouse_event={}; return event;
}
inline void ClearMenuMouse() { TakeMenuMouse(); TakeMenuWheel(); mouse_menu_active.store(false); }
} // namespace bbr
