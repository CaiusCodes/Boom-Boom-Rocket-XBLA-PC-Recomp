#pragma once
#include "menu_mouse.h"
#include "title_screen_state.h"
#include "visualiser_music_guest.h"
#include "keycap_icons.h"
#include <vector>
#include <limits>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

// Only the guest UI thread reads these objects. The window thread publishes
// coordinates, never guest pointers. Bounds come from the native rendered quads.
struct BbrMouseRow {
    uint32_t object,index,type;
    float left,top,right,bottom;
};
static std::vector<BbrMouseRow> g_bbr_mouse_rows;
static bbr::MenuMouseEvent g_bbr_mouse_pending;
static unsigned g_bbr_mouse_steps=0;
static bbr::SongWheel g_bbr_song_wheel;
// A song list the mouse is driving is frozen: every frame its first row shown
// (top) and its drawn position (current, eased towards target) are set from
// here, so the game's own scroll and easing never move it; only the scroll
// zones and the wheel move target. Each list's scroll as last drawn is kept
// for the trace. first/last: the highlights mouse steps can lead to; any
// other highlight came from a key or pad, which hands the list back.
struct BbrSongAnchor {
    uint32_t object=0; int top=0,first=0,last=0; bool active=false;
    float target=0,current=0; int64_t ms=0;
};
static BbrSongAnchor g_bbr_song_anchor;
static std::vector<std::pair<uint32_t,float>> g_bbr_song_scroll;
// Where the pointer rests on a song list, for the scroll zones (SongScrollZone),
// and when a zone may step next.
static bbr::MenuPoint g_bbr_song_pointer;
static int64_t g_bbr_song_zone_next_ms=0;
// A mouse Up/Down the game hasn't applied yet: no further step is sent until
// it has (or a few frames pass), so fast moves never queue extra steps.
struct BbrSongStep { uint32_t object=0; int from=-1,frames=0; };
static BbrSongStep g_bbr_song_step;
// BBR_TRACE_SONG_HOVER=<file>: logs each mouse step, when the game applies it,
// and each scroll the hold undoes. Off by default.
static void BbrSongTrace(const char* format,...) {
    static FILE* file=[]() -> FILE* {
#ifdef _WIN32
        char* path=nullptr;size_t length=0;
        if(_dupenv_s(&path,&length,"BBR_TRACE_SONG_HOVER") || !path) return nullptr;
        FILE* f=nullptr;
        if(*path) fopen_s(&f,path,"a");
        std::free(path);
        return f;
#else
        const char* path=std::getenv("BBR_TRACE_SONG_HOVER");
        return path && *path ? std::fopen(path,"a") : nullptr;
#endif
    }();
    if(!file) return;
    const auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    std::fprintf(file,"%lld ",static_cast<long long>(ms));
    va_list args;va_start(args,format);std::vfprintf(file,format,args);va_end(args);
    std::fputc(0x0A,file);std::fflush(file);
}
static bbr::SpinnerClickCycle g_bbr_settings_click_cycle;
// Hover moving a list's highlight step by step: the list and how far the
// highlight was from the hovered row before the last step.
struct BbrListStep { uint32_t object=0,distance=0; };
static BbrListStep g_bbr_list_step;
bool BBR_IsSettingsScreen();
bool BBR_IsPlayerNameSpinner(uint32_t object);  // Settings > Player Name.
bool BBR_TakeSettingsClickCycle(uint32_t object) {
    return g_bbr_settings_click_cycle.Take(object);
}
static float BbrGuestFloat(uint8_t* base,uint32_t address) {
    PPCRegister value{}; value.u32=REX_LOAD_U32(address); return value.f32;
}
// The menus' move sound, as the UI scripts' PlaySound(SoundEffect.Move) plays
// it (sub_8209DBF0): effect 64 at the current profile's sound effect volume.
// For selection moves the PC rows make themselves, which the scripts never see.
void BBR_PlayMoveSound(PPCContext& ctx,uint8_t* base) {
    const auto saved=ctx;
    const uint32_t profile=REX_LOAD_U32(0x821BEA40);
    ctx.r3.u32=0x821C1420;ctx.r4.u32=64;ctx.r5.u32=0;ctx.r6.u32=0;ctx.r7.u32=0;ctx.r8.u32=0;
    ctx.f1.f64=BbrGuestFloat(base,0x821BEA54+profile*3432);
    sub_82077930(ctx,base);
    ctx=saved;
}
static bool BBR_InPopupList(uint8_t* base,uint32_t object) {
    if(!REX_LOAD_U8(0x821A1D0D)) return false;
    const uint32_t head=REX_LOAD_U32(0x821D46D0+484+4);
    if(!head) return false;
    uint32_t node=REX_LOAD_U32(head);
    for(unsigned n=0;node && node!=head && n<256;++n) {
        if(REX_LOAD_U32(node+8)==object) return true;
        node=REX_LOAD_U32(node);
    }
    return false;
}
bool BBR_HideControllerHint(uint8_t* base,uint32_t object) {
    if(bbr::physical_controller_connected.load() || bbr::gameplay_screen_active.load()) return false;
    // Only standalone controller hints, not instructional paragraphs or menus.
    const uint32_t id=REX_LOAD_U32(object+752);
    const bool hint=id==0x3E || (id>=0x5F && id<=0x64) || id==0x67 ||
        (id>=0x6B && id<=0x6E) || (id>=0x8E && id<=0x91) || id==0xB4 ||
        id==0xB7 || id==0xCF || (id>=0xD9 && id<=0xDC) || id==0xF2 ||
        id==0xFB || id==0x100 || id==0x111 || id==0x115 || id==0x11A;
    return hint && !BBR_InPopupList(base,object);
}
static uint32_t g_bbr_popup_text=0,g_bbr_popup_matrix=0;
// Button prompts inside a message box that a click can press: B prompts go back,
// Select music opens the file picker, the rest confirm (A).
static bool BbrBackPrompt(uint32_t id) {return id==0x62 || id==0x63 || id==0x64 || id==0x90;}
static bool BbrClickablePrompt(uint32_t id) {
    return BbrBackPrompt(id) || (id>=0x5F && id<=0x61) || id==0x67 || id==0x8F || id==0x91 ||
        id==0xB7 || id==0xCF || id==0x100 || id==0x111;
}
void BBR_BeginPopupText(uint8_t* base,uint32_t object,uint32_t matrix) {
    const uint32_t id=REX_LOAD_U32(object+752);
    // The Visualiser's intro box is part of its screen, not a modal popup.
    g_bbr_popup_text=BbrClickablePrompt(id) && (BBR_InPopupList(base,object) ||
        bbr::visualiser_screen_active.load())?object:0;
    if(bbr::music::InVisualiserVisit()) BBR_LogVisualiserText(base,object,id);
    g_bbr_popup_matrix=matrix;
}
void BBR_EndPopupText() {g_bbr_popup_text=0;}
void BBR_RecordPopupText(uint8_t* base,float width,float height,uint32_t justify) {
    if(!g_bbr_popup_text || g_bbr_mouse_rows.size()>=256 ||
       !std::isfinite(width) || !std::isfinite(height) || width<=0 || height<=0) return;
    BbrMouseRow row{g_bbr_popup_text,REX_LOAD_U32(g_bbr_popup_text+752),1,1e9f,1e9f,-1e9f,-1e9f};
    const float left=justify==1?-width*.5f:justify==2?-width:0;
    // Native measured font width, font height, and composed parent/effect matrix.
    for(unsigned corner=0;corner<4;++corner) {
        const float x=left+(corner&1?width:0),y=corner&2?height:0;
        const uint32_t m=g_bbr_popup_matrix;
        const float tx=x*BbrGuestFloat(base,m)+y*BbrGuestFloat(base,m+16)+BbrGuestFloat(base,m+48);
        const float ty=x*BbrGuestFloat(base,m+4)+y*BbrGuestFloat(base,m+20)+BbrGuestFloat(base,m+52);
        if(!std::isfinite(tx)||!std::isfinite(ty)) return;
        row.left=std::min(row.left,tx);row.right=std::max(row.right,tx);
        row.top=std::min(row.top,ty);row.bottom=std::max(row.bottom,ty);
    }
    if(row.right>row.left && row.bottom>row.top) g_bbr_mouse_rows.push_back(row);
}
void BBR_RecordMouseRow(uint8_t* base,uint32_t object,uint32_t index,uint32_t type) {
    if(g_bbr_mouse_rows.size()>=256) return;
    BbrMouseRow row{object,index,type,1e9f,1e9f,-1e9f,-1e9f};
    const uint32_t first=type==2?888:868;
    for(unsigned quad=0;quad<3;++quad) for(unsigned vertex=0;vertex<4;++vertex) {
        // Menu rendering updates end-left, middle, and end-right at slots
        // 0/1/3; slot 2 is a separate effect and is not this row's bounds.
        const unsigned slot=type==2 && quad==2?3:quad;
        const uint32_t p=object+first+slot*152+vertex*32;
        const float x=BbrGuestFloat(base,p),y=BbrGuestFloat(base,p+4);
        if(!std::isfinite(x)||!std::isfinite(y)) return;
        row.left=std::min(row.left,x);row.right=std::max(row.right,x);
        row.top=std::min(row.top,y);row.bottom=std::max(row.bottom,y);
    }
    if(row.right>row.left && row.bottom>row.top) g_bbr_mouse_rows.push_back(row);
}
static void BBR_ClearMouseState() {
    g_bbr_mouse_rows.clear();g_bbr_mouse_pending={};g_bbr_mouse_steps=0;bbr::ClearMenuMouse();
    g_bbr_song_wheel={};g_bbr_song_anchor={};g_bbr_song_scroll.clear();
    g_bbr_song_pointer={};g_bbr_song_zone_next_ms=0;g_bbr_song_step={};
    g_bbr_settings_click_cycle.Clear();
    g_bbr_list_step={};
}
// A song list's scroll state (sub_82094D40 draws it, sub_82094790/858 step it).
// +772 is minus the highlight's slot in the window, so the first row shown is
// top = selected + (+772); +776 is the scroll animation, easing to 0 each frame.
// The list is drawn shifted up by
//   top*spacing + animation + (when it scrolls) the extra heights of the rows
//   above the highlight,
// which `scroll` holds: keeping it the same keeps every row where it is.
struct BbrSongList {
    uint32_t object=0;
    // visible: whole rows in the game's window (its own Up/Down margins use
    // it); shown: rows the mouse may use, one more when 75% of the next row
    // shows (Choose Song: 5 and 6; the 6th sits fully above the Rating boxes).
    int count=0,selected=0,top=0,visible=0,shown=0;
    float spacing=0,animation=0,heights=0;
    bool valid=false;
    float scroll() const {return top*spacing+animation+heights;}
};
static BbrSongList BbrReadSongList(uint8_t* base,uint32_t object) {
    BbrSongList l;
    l.object=object;
    const uint32_t items=REX_LOAD_U32(object+692);
    l.count=int32_t(REX_LOAD_U32(object+696));
    l.selected=int32_t(REX_LOAD_U32(object+700));
    l.spacing=BbrGuestFloat(base,object+796);
    l.animation=BbrGuestFloat(base,object+776);
    const float height=BbrGuestFloat(base,object+32);
    if(!items || l.count<=0 || l.count>4096 || l.selected<0 || l.selected>=l.count ||
       !std::isfinite(l.spacing) || l.spacing<=0 || !std::isfinite(height) ||
       !std::isfinite(l.animation)) return l;
    l.visible=int(height/l.spacing);
    l.shown=height/l.spacing-l.visible>=.5f?l.visible+1:l.visible;
    l.top=l.selected+int32_t(REX_LOAD_U32(object+772));
    if(l.visible<l.count) for(int i=0;i<l.selected;++i) l.heights+=BbrGuestFloat(base,items+i*116+104);
    l.valid=l.visible>0 && std::isfinite(l.heights);
    return l;
}
// Shows the list from row `want_top` (or as near as it can), animating from
// where it was drawn at `scroll` the way the game's own scrolling does.
static void BbrPlaceSongList(uint8_t* base,uint32_t object,float scroll,int want_top) {
    const auto l=BbrReadSongList(base,object);
    if(!l.valid || !std::isfinite(scroll)) return;
    const int top=bbr::SongListTop(l.count,l.visible,l.selected,want_top);
    PPCRegister animation{};animation.f32=scroll-top*l.spacing-l.heights;
    if(!std::isfinite(animation.f32)) return;
    REX_STORE_U32(object+772,uint32_t(top-l.selected));
    REX_STORE_U32(object+776,animation.u32);
}
// Sets a frozen list's window and drawn position for this frame.
static void BbrPinSongList(uint8_t* base,BbrSongAnchor& a,int64_t now) {
    const auto l=BbrReadSongList(base,a.object);
    if(!l.valid) return;
    const int top=bbr::SongListTop(l.count,l.shown,l.selected,a.top);
    if(top!=a.top) {a.target+=(top-a.top)*l.spacing;a.top=top;}
    const float dt=a.ms?std::min(.1f,float(now-a.ms)/1000.f):0.f;
    a.ms=now;
    a.current+=(a.target-a.current)*(1.f-std::exp(-12.f*dt));
    if(std::abs(a.target-a.current)<.01f) a.current=a.target;
    PPCRegister animation{};animation.f32=a.current-top*l.spacing-l.heights;
    if(!std::isfinite(animation.f32)) return;
    if(l.top!=top) BbrSongTrace("pin %08X sel %d: game top %d, kept %d",a.object,l.selected,l.top,top);
    REX_STORE_U32(a.object+772,uint32_t(top-l.selected));
    REX_STORE_U32(a.object+776,animation.u32);
}
// Called by the list draw (sub_82094D40) before it lays the rows out. The game
// applies a mouse Up/Down later in the frame than BBR_MouseUiFrame, scrolls at
// its margins and eases that a step before drawing, so pinning only in the
// mouse frame let one frame through at the game's position (a bounce of a few
// pixels on every step that scrolled). Pinning here as well means the list is
// always drawn at the frozen position.
extern "C" void BBR_BeforeListDraw(uint8_t* base,uint32_t object) {
    auto& a=g_bbr_song_anchor;
    if(!a.active || a.object!=object || !bbr::song_select_active.load()) return;
    const int selected=int32_t(REX_LOAD_U32(object+700));
    if(selected<a.first || selected>a.last) return; // a key or pad moved it
    BbrPinSongList(base,a,std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
// Starts or keeps freezing list `l` (as it was before this frame's step), and
// moves it `scroll_rows` rows (zones, wheel).
static void BbrHoldSongList(const BbrSongList& l,int first,int last,int scroll_rows) {
    auto& a=g_bbr_song_anchor;
    if(!l.valid) return;
    if(!a.active || a.object!=l.object)
        // Let a scroll the game was still easing settle, then stay there.
        a={l.object,l.top,first,last,true,l.top*l.spacing+l.heights,l.scroll(),0};
    a.first=first;a.last=last;
    a.top+=scroll_rows;a.target+=scroll_rows*l.spacing;
}
static void BBR_MouseUiFrame(PPCContext& ctx,uint8_t* base,uint32_t manager) {
    {
        // Keyboard keycaps in place of the in-song A/B/X/Y balls (keycap_icons.h).
        const bool in_song=bbr::gameplay_screen_active.load() && !bbr::visualiser_screen_active.load();
        bbr::keycaps::Frame(base,in_song && !bbr::physical_controller_connected.load() &&
            !REX_LOAD_U8(0x821A1D0D),in_song);
    }
    auto rows=std::move(g_bbr_mouse_rows);g_bbr_mouse_rows.clear();
    // Gameplay keeps the mouse for itself, except for message boxes and pause
    // menus over it (modal) and the Visualiser, which has no mouse controls.
    const bool over_gameplay=bbr::gameplay_screen_active.load() &&
        (REX_LOAD_U8(0x821A1D0D) || bbr::visualiser_screen_active.load());
    bbr::mouse_menu_over_gameplay.store(over_gameplay);
    if((bbr::gameplay_screen_active.load() && !over_gameplay) || bbr::overlay_captures_input.load()) {
        BBR_ClearMouseState();return;
    }
    // Validate against the current live list, including modal popups. A deleted
    // row or the underlying Settings menu must never receive a popup click.
    const uint32_t list=0x821D46D0+(REX_LOAD_U8(0x821A1D0D)?484:468);
    const uint32_t head=REX_LOAD_U32(list+4);
    if(!head) {BBR_ClearMouseState();return;}
    std::vector<uint32_t> live;
    uint32_t node=REX_LOAD_U32(head);
    for(unsigned n=0;node && node!=head && n<256;++n) {
        live.push_back(REX_LOAD_U32(node+8));node=REX_LOAD_U32(node);
    }
    rows.erase(std::remove_if(rows.begin(),rows.end(),[&](const BbrMouseRow& r) {
        return std::find(live.begin(),live.end(),r.object)==live.end();
    }),rows.end());
    // Modal clicks are consumed even before their first rendered frame, so
    // clicking blank space never falls back to an unconditional virtual A.
    bbr::mouse_menu_active.store(!rows.empty() || REX_LOAD_U8(0x821A1D0D));
    auto event=bbr::TakeMenuMouse();
    if(static const char* trace=std::getenv("BBR_TRACE_SONG_LIST"); trace && bbr::song_select_active.load()) {
        // TEMP trace: the song list's scroll fields, to learn when it scrolls.
        static std::string last;
        std::string line;
        char buf[256];
        uint32_t traced=0;
        for(const auto& row:rows) {
            if(row.type!=2 || row.object==traced) continue;
            traced=row.object;
            const uint32_t o=row.object,items=REX_LOAD_U32(o+692),count=REX_LOAD_U32(o+696);
            std::snprintf(buf,sizeof(buf),"list %08X count %u sel %u off772 %d f776 %.2f s796 %.2f h32 %.2f y8 %.2f |",
                o,count,REX_LOAD_U32(o+700),int32_t(REX_LOAD_U32(o+772)),BbrGuestFloat(base,o+776),
                BbrGuestFloat(base,o+796),BbrGuestFloat(base,o+32),BbrGuestFloat(base,o+8));
            line+=buf;
            for(uint32_t i=0;items && i<count && i<12;++i) {
                std::snprintf(buf,sizeof(buf)," %u:h%.1f,e%u",i,BbrGuestFloat(base,items+i*116+104),REX_LOAD_U8(items+i*116+112));
                line+=buf;
            }
            for(const auto& r:rows) if(r.object==o) {
                std::snprintf(buf,sizeof(buf)," [%u %.0f-%.0f]",r.index,r.top,r.bottom);line+=buf;
            }
        }
        if(line!=last) {
            last=line;
            if(FILE* f=std::fopen(trace,"a")) {std::fprintf(f,"%s\n",line.c_str());std::fclose(f);}
        }
    }
    if(bbr::song_select_active.load() && !REX_LOAD_U8(0x821A1D0D)) {
        // Song lists: hovering highlights the song under the pointer without
        // scrolling the list (rows never move under a still pointer), the
        // wheel scrolls the list a row per notch with the highlight keeping
        // its place on screen, and a click picks the song under the pointer
        // (or the highlighted one, off the list). Keys and pads are the game's.
        std::vector<uint32_t> lists;
        for(const auto& row:rows)
            if(row.type==2 && std::find(lists.begin(),lists.end(),row.object)==lists.end())
                lists.push_back(row.object);
        // Keys and pads take the list back: the game scrolls it as usual.
        if(REX_LOAD_U32(manager+2560)!=0) g_bbr_song_anchor={};
        const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        std::vector<std::pair<uint32_t,float>> drawn;
        for(uint32_t object:lists) {
            const auto l=BbrReadSongList(base,object);
            if(!l.valid) continue;
            float last=l.scroll();
            for(const auto& [o,scroll]:g_bbr_song_scroll) if(o==object) last=scroll;
            if(g_bbr_song_anchor.active && g_bbr_song_anchor.object==object &&
               (l.selected<g_bbr_song_anchor.first || l.selected>g_bbr_song_anchor.last))
                g_bbr_song_anchor={};
            if(g_bbr_song_anchor.active && g_bbr_song_anchor.object==object) {
                BbrPinSongList(base,g_bbr_song_anchor,now);
                if(std::abs(BbrReadSongList(base,object).scroll()-last)>.01f)
                    BbrSongTrace("moved %08X sel %d scroll %.2f->%.2f target %.2f",object,l.selected,
                        last,BbrReadSongList(base,object).scroll(),g_bbr_song_anchor.target);
            } else if(bbr::SongListTop(l.count,l.visible,l.selected,l.top)!=l.top) {
                // After hovering, the game's own Up/Down can step the highlight
                // just off either end of the window: scroll to it.
                BbrPlaceSongList(base,object,l.scroll(),l.top);
            }
            drawn.emplace_back(object,BbrReadSongList(base,object).scroll());
        }
        g_bbr_song_scroll=std::move(drawn);
        g_bbr_song_wheel.Add(bbr::TakeMenuWheel(),now);
        if(event.dirty) {
            const bool click=event.click || (g_bbr_mouse_pending.dirty && g_bbr_mouse_pending.click);
            g_bbr_mouse_pending=event;g_bbr_mouse_pending.click=click;
            g_bbr_mouse_steps=0;g_bbr_list_step={};
            g_bbr_song_pointer=event.point;
        }
        if(REX_LOAD_U32(manager+2560)!=0) {
            // Keys and pads win, also over a pointer resting in a scroll zone.
            g_bbr_song_wheel={};g_bbr_mouse_pending={};g_bbr_song_pointer={};return;
        }
        const auto saved=ctx;
        auto action=[&](uint32_t text) {
            ctx.r3.u32=manager;ctx.r4.u32=text;ctx.f1.f64=0;ctx.f2.f64=0;
            sub_820A3808(ctx,base);ctx=saved;
        };
        // Sends Up/Down (the game's step, with its sound and song details),
        // then freezes the list `scroll_rows` rows on from where it was: the
        // list that moved, or `object` (the hovered one) if the game hasn't
        // moved it yet. Pinning straight away undoes any scroll the game
        // started for the step before it is drawn.
        auto step=[&](uint32_t text,int scroll_rows,uint32_t object,uint32_t hover_to) {
            std::vector<BbrSongList> before;
            for(uint32_t o:lists) before.push_back(BbrReadSongList(base,o));
            action(text);
            bool any_moved=false;
            const BbrSongList* held=nullptr;
            int rank=0; // 3: moved and hovered, 2: moved, 1: hovered (or any, for the wheel)
            for(const auto& b:before) {
                if(!b.valid) continue;
                const bool moved=int32_t(REX_LOAD_U32(b.object+700))!=b.selected;
                if(moved) any_moved=true;
                const int r=moved?(b.object==object?3:2):(b.object==object || !object?1:0);
                if(r>rank) {rank=r;held=&b;}
            }
            if(held) {
                BbrSongTrace("step %s %08X sel %d->%d top %d scroll %.2f%s",text==0x820049D0?"up":"down",
                    held->object,held->selected,int32_t(REX_LOAD_U32(held->object+700)),held->top,
                    held->scroll(),any_moved?"":" (not applied yet)");
                if(!any_moved) g_bbr_song_step={held->object,held->selected,0};
                // The wheel's step, or the rest of the way to the hovered row.
                const int to=object?int(hover_to):held->selected+(scroll_rows<0?-1:1);
                BbrHoldSongList(*held,std::min(held->selected,to),std::max(held->selected,to),scroll_rows);
                BbrPinSongList(base,g_bbr_song_anchor,now);
            }
        };
        if(g_bbr_song_step.object) {
            // Wait for the game to apply the last mouse step before the next.
            const int selected=int32_t(REX_LOAD_U32(g_bbr_song_step.object+700));
            if(selected!=g_bbr_song_step.from) {
                BbrSongTrace("applied %08X sel %d->%d after %d frames",g_bbr_song_step.object,
                    g_bbr_song_step.from,selected,g_bbr_song_step.frames);
                g_bbr_song_step={};
            } else if(++g_bbr_song_step.frames>6) {
                BbrSongTrace("ignored %08X sel %d",g_bbr_song_step.object,selected);
                g_bbr_song_step={};
            } else return;
        }
        if(const int direction=g_bbr_song_wheel.Next(now)) {
            step(direction>0?0x820049D0:0x820049C4,direction>0?-1:1,0,0); // BUTTON_UP / BUTTON_DOWN
            // The rows moved under the pointer: a hover from before is stale.
            g_bbr_mouse_pending={};g_bbr_list_step={};
            return;
        }
        // Scroll zones: a pointer resting over the title and first row, or over
        // the last row and the Rating boxes, steps the highlight that way every
        // 150 ms, as a held D-pad does: to the window's edge without scrolling,
        // then scrolling a row at a time, stopping at the first or last song.
        const int zone=bbr::SongScrollZone(g_bbr_song_pointer);
        if(!zone) g_bbr_song_zone_next_ms=0;
        if(zone && g_bbr_mouse_pending.dirty && !g_bbr_mouse_pending.click) {
            g_bbr_mouse_pending={};g_bbr_list_step={};
        }
        if(!g_bbr_mouse_pending.dirty) {
            if(!zone || now<g_bbr_song_zone_next_ms) return;
            uint32_t object=0;
            for(uint32_t o:lists) if(!object || (g_bbr_song_anchor.active && o==g_bbr_song_anchor.object)) object=o;
            const auto l=BbrReadSongList(base,object);
            if(!l.valid || (zone<0 && l.selected<=0) || (zone>0 && l.selected>=l.count-1)) return;
            const int slot=l.selected-l.top;
            const bool edge=zone<0?slot<=0:slot>=l.shown-1;
            step(zone<0?0x820049D0:0x820049C4,edge?zone:0,object,uint32_t(l.selected+zone)); // UP / DOWN
            g_bbr_song_zone_next_ms=now+150;
            return;
        }
        if(++g_bbr_mouse_steps>64) {g_bbr_mouse_pending={};g_bbr_list_step={};return;}
        const auto point=g_bbr_mouse_pending.point;
        // Hit test against the rows' resting slots, not their drawn shapes: the
        // highlighted row slides and grows, so its drawn box moves under a still
        // pointer. Slot centres and width come from the other rows (row i
        // centred at a + i*d); the highlighted row keeps the pointer until it is
        // 15% of a row past the halfway line, so a boundary never flips.
        const BbrMouseRow* target=nullptr;
        bool slotted=false;
        if(point.valid) {
            uint32_t object=0;
            for(const auto& row:rows) if(row.type==2 && REX_LOAD_U8(row.object+688)) {object=row.object;break;}
            const auto l=BbrReadSongList(base,object);
            double n=0,si=0,sy=0,sii=0,siy=0;float left=1e9f,right=-1e9f;
            for(const auto& row:rows) {
                if(row.object!=object || int(row.index)==l.selected) continue;
                const double i=row.index,y=(row.top+row.bottom)*.5;
                n+=1;si+=i;sy+=y;sii+=i*i;siy+=i*y;
                left=std::min(left,row.left);right=std::max(right,row.right);
            }
            const double det=n*sii-si*si;
            const double d=det!=0?(n*siy-si*sy)/det:0,a=n>0?(sy-d*si)/n:0;
            if(l.valid && n>=2 && d>1) {
                slotted=true;
                if(point.x>=left && point.x<right) {
                    // Each row's own centre (rows below an expanded highlight
                    // sit lower than the fit); the highlighted row's from its
                    // neighbours, or the fit.
                    auto centre=[&](int index,bool& found) {
                        double sum=0;int count=0;
                        for(const auto& row:rows) {
                            if(row.object!=object) continue;
                            const double c=(row.top+row.bottom)*.5;
                            if(int(row.index)==index && index!=l.selected) {found=true;return c;}
                            if(index==l.selected && int(row.index)==index-1) {sum+=c+d;++count;}
                            if(index==l.selected && int(row.index)==index+1) {sum+=c-d;++count;}
                        }
                        found=index==l.selected;
                        return count?sum/count:a+d*index;
                    };
                    bool found=false;
                    const double selected=centre(l.selected,found);
                    int best=-1;double distance=1e9;
                    if(std::abs(point.y-selected)<.65*d) best=l.selected;
                    else for(const auto& row:rows) {
                        if(row.object!=object) continue;
                        bool ok=false;const double c=centre(int(row.index),ok);
                        if(ok && std::abs(point.y-c)<distance) {distance=std::abs(point.y-c);best=int(row.index);}
                    }
                    if(best>=0 && (best==l.selected || distance<.6*d))
                        for(const auto& row:rows)
                            if(row.object==object && int(row.index)==best) target=&row;
                }
                if(!target && !g_bbr_mouse_pending.click) {g_bbr_mouse_pending={};g_bbr_list_step={};return;}
            }
        }
        // Fallback (too few rows to place the slots): drawn boxes, the
        // highlighted row keeping the pointer anywhere inside it.
        if(point.valid && !slotted) for(const auto& row:rows) {
            if(row.type!=2 || !REX_LOAD_U8(row.object+688) || point.x<row.left || point.x>=row.right) continue;
            const bool highlighted=REX_LOAD_U32(row.object+700)==row.index;
            const float inset=highlighted?0.f:std::min(2.f,(row.bottom-row.top)*.2f);
            if(point.y<row.top+inset || point.y>=row.bottom-inset) continue;
            if(highlighted || !target || REX_LOAD_U32(target->object+700)!=target->index) target=&row;
        }
        if(target) {
            // Only rows wholly inside the list's window, never one half scrolled off.
            const auto l=BbrReadSongList(base,target->object);
            const uint32_t items=REX_LOAD_U32(target->object+692);
            if(!l.valid || int(target->index)>=l.count || int(target->index)<l.top ||
               int(target->index)>=l.top+l.shown ||
               !REX_LOAD_U8(items+target->index*116+112)) {
                g_bbr_mouse_pending={};g_bbr_list_step={};return;
            }
            const uint32_t object=target->object,current=uint32_t(l.selected);
            // The mouse holds this list still on the way to the hovered row.
            BbrHoldSongList(l,std::min(l.selected,int(target->index)),std::max(l.selected,int(target->index)),0);
            if(current!=target->index) {
                // A step per frame, as for the other lists; a list that ignores
                // Up/Down is set directly, silently.
                const uint32_t distance=current>target->index?current-target->index:target->index-current;
                if(g_bbr_list_step.object!=object || distance<g_bbr_list_step.distance) {
                    g_bbr_list_step={object,distance};
                    step(target->index>current?0x820049C4:0x820049D0,0,object,target->index); // BUTTON_DOWN / BUTTON_UP
                    return; // Confirm only once the highlight has reached the row.
                }
                ctx.r3.u32=object;ctx.r4.u32=REX_LOAD_U32(items+target->index*116+4);
                sub_82094928(ctx,base);ctx=saved;
                BbrPinSongList(base,g_bbr_song_anchor,now);
                BbrSongTrace("direct %08X sel %d->%u top %d",object,l.selected,target->index,l.top);
            }
            g_bbr_list_step={};
        }
        // A click away from the list still picks the highlighted song, as before.
        if(g_bbr_mouse_pending.click && point.valid) action(0x820049B8); // BUTTON_NEXT
        g_bbr_mouse_pending={};
        return;
    }
    bbr::TakeMenuWheel();g_bbr_song_wheel={};
    if(event.dirty) {g_bbr_mouse_pending=event;g_bbr_mouse_steps=0;g_bbr_list_step={};}
    if(!g_bbr_mouse_pending.dirty) return;
    // Keyboard/controller input wins; do not fight a stationary mouse cursor.
    if(REX_LOAD_U32(manager+2560)!=0 || ++g_bbr_mouse_steps>16) {g_bbr_mouse_pending={};return;}
    const auto point=g_bbr_mouse_pending.point;
    const BbrMouseRow* target=nullptr;
    if(point.valid) for(const auto& row:rows) {
        if(point.x>=row.left && point.x<row.right && point.y>=row.top && point.y<row.bottom &&
           REX_LOAD_U8(row.object+688)!=0) target=&row;
    }
    if(!target) {g_bbr_mouse_pending={};return;}
    const uint32_t object=target->object;
    const auto saved=ctx;
    auto action=[&](uint32_t text) {
        ctx.r3.u32=manager;ctx.r4.u32=text;ctx.f1.f64=0;ctx.f2.f64=0;
        sub_820A3808(ctx,base);ctx=saved;
    };
    if(target->type==1) {
        if(g_bbr_mouse_pending.click) {
            if(target->index==0x111) bbr::music::RequestSelectMusic();
            else action(BbrBackPrompt(target->index)?0x820049AC:0x820049B8);
        }
    } else if(target->type==2) {
        const uint32_t items=REX_LOAD_U32(object+692),count=REX_LOAD_U32(object+696);
        if(!items || target->index>=count || !REX_LOAD_U8(items+target->index*116+112)) {
            g_bbr_mouse_pending={};return;
        }
        const uint32_t current=REX_LOAD_U32(object+700);
        if(current!=target->index) {
            // Step with the game's own Up/Down, one per UI frame, as a controller
            // does: the list then plays its move sound and skips disabled items
            // itself. If a step didn't bring the highlight closer (a list that
            // ignores Up/Down), select the row directly, silently, as before.
            const uint32_t distance=current>target->index?current-target->index:target->index-current;
            if(g_bbr_list_step.object!=object || distance<g_bbr_list_step.distance) {
                g_bbr_list_step={object,distance};
                action(target->index>current?0x820049C4:0x820049D0); // BUTTON_DOWN / BUTTON_UP
                return; // Confirm only once the highlight has reached the row.
            }
            ctx.r3.u32=object;ctx.r4.u32=REX_LOAD_U32(items+target->index*116+4);
            sub_82094928(ctx,base);ctx=saved;
        }
        g_bbr_list_step={};
        if(g_bbr_mouse_pending.click) action(0x820049B8); // BUTTON_NEXT
    } else {
        // Drive the original Lua selection state, rather than changing only
        // the visual highlight and leaving the next Up/Down action out of sync.
        uint32_t selected=0;
        for(const auto& row:rows) if(row.type==6 && REX_LOAD_U8(row.object+687)) selected=row.object;
        if(selected && selected!=object) {
            action(BbrGuestFloat(base,selected+8)<BbrGuestFloat(base,object+8)?0x820049C4:0x820049D0);
            return; // Confirm only after the selected row has actually changed.
        }
        if(g_bbr_mouse_pending.click) {
            const uint32_t count=REX_LOAD_U32(object+696);
            // Reset display etc., and Player Name (a click opens its text box).
            if(count==1 || BBR_IsPlayerNameSpinner(object)) action(0x820049B8);
            else if(BBR_IsSettingsScreen() && !REX_LOAD_U8(0x821A1D0D)) {
                g_bbr_settings_click_cycle.Arm(object);
                action(0x82004658); // Advance, regardless of click position.
            }
            else action(point.x<(target->left+target->right)*.5f?0x82004668:0x82004658);
        }
    }
    g_bbr_mouse_pending={};
}
