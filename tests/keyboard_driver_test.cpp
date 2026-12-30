#include <cmath>
#include "src/keyboard_driver.h"
#include "src/runtime_shortcuts.h"
#include "src/rocket_labels.h"
#include "src/graphics_options.h"
#include "src/graphics_backend.h"
#include "src/config_keep.h"
#include "src/startup_guard.h"
#include "src/visualiser_music.h"
#include "src/title_screen_state.h"
#include <rex/input/input_system.h>
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <vector>
#include <algorithm>
using X_RESULT = rex::X_RESULT;
#ifndef BBR_SOURCE_DIR
#define BBR_SOURCE_DIR "."
#endif

void Check(bool ok, const char* name) {
  if (!ok) throw std::runtime_error(name);
  std::cout << "PASS: " << name << std::endl;
}
auto Key(uint16_t key, bool repeat = false, bool alt = false) {
  return rex::ui::KeyEvent(nullptr, static_cast<rex::ui::VirtualKey>(key), 1, repeat, false, false, alt, false);
}
uint16_t Poll(BbrKeyboardDriver& driver) {
  rex::input::X_INPUT_STATE state{};
  driver.GetState(0, &state); return state.gamepad.buttons;
}
class PhysicalPad final : public rex::input::InputDriver {
 public:
  using X_STATUS = rex::X_STATUS; using X_RESULT = rex::X_RESULT;
  PhysicalPad() : InputDriver(nullptr, 0) {}
  X_STATUS Setup() override { return X_STATUS_SUCCESS; }
  X_RESULT GetCapabilities(uint32_t, uint32_t, rex::input::X_INPUT_CAPABILITIES*) override { return X_ERROR_SUCCESS; }
  X_RESULT GetState(uint32_t, rex::input::X_INPUT_STATE* state) override {
    *state = {}; state->gamepad.buttons = 0x8000; return X_ERROR_SUCCESS;
  }
  X_RESULT SetState(uint32_t, rex::input::X_INPUT_VIBRATION*) override { return X_ERROR_SUCCESS; }
  X_RESULT GetKeystroke(uint32_t, uint32_t, rex::input::X_INPUT_KEYSTROKE*) override { return X_ERROR_EMPTY; }
};
int main() {
 try {
  {
    // Visualiser music: any input becomes 48 kHz stereo for the capture callback.
    std::vector<float> out; bbr::music::Resampler r;
    std::vector<float> stereo(4800*2); for(size_t i=0;i<4800;++i){stereo[i*2]=float(i);stereo[i*2+1]=-float(i);}
    bbr::music::ResampleToStereo48k(stereo.data(),4800,2,48000,r,out);
    Check(out.size()>=4799*2 && out[2]==1.f && out[3]==-1.f,"48 kHz stereo passes through unchanged");
    out.clear(); r={};
    std::vector<float> mono(4410,0.5f);
    bbr::music::ResampleToStereo48k(mono.data(),2205,1,44100,r,out);
    bbr::music::ResampleToStereo48k(mono.data()+2205,2205,1,44100,r,out);
    Check(std::abs(long(out.size()/2)-4800)<=2 && out[0]==0.5f && out[1]==0.5f,"44.1 kHz mono becomes 48 kHz stereo across blocks");
    const wchar_t one[]=L"C:\\Music\\a.mp3\0\0";
    const wchar_t many[]=L"C:\\Music\0b.mp3\0a.flac\0\0";
    auto single=bbr::music::ParseMultiSelect(one,sizeof(one)/sizeof(wchar_t));
    auto multi=bbr::music::ParseMultiSelect(many,sizeof(many)/sizeof(wchar_t));
    Check(single.size()==1 && single[0]==L"C:\\Music\\a.mp3" && multi.size()==2 &&
          multi[0]==L"C:\\Music\\b.mp3" && multi[1]==L"C:\\Music\\a.flac","file picker results list every chosen file");
    Check(bbr::IsVisualiserScreen("Ingame\\Hud_Visualiser.lua") && !bbr::IsVisualiserScreen("Ingame\\Hud.lua"),
          "music plays only on the Visualiser screen");
    Check(bbr::music::EndsVisualiserVisit("Main\\MainMenu.lua") && bbr::music::EndsVisualiserVisit("Ingame\\Hud.lua") &&
          !bbr::music::EndsVisualiserVisit("Ingame\\Pause.lua"),"menus end a Visualiser visit; its pause menu does not");
  }
  Check(bbr::TitlePromptId(0x2B,true,false)==0x16B &&
        bbr::TitlePromptId(0x2B,true,true)==0x2B,
        "title prompt follows physical controller presence");
  Check(bbr::TitlePromptId(0x2B,false,false)==0x2B &&
        bbr::TitlePromptId(0x62,true,false)==0x62,
        "any-key prompt does not replace other screens or text");
  Check(bbr::IsTitleStartKey('Q') && bbr::IsTitleStartKey(0x1B) &&
        bbr::IsTitleStartKey(0x0D) && bbr::IsTitleStartKey(0x70),
        "any-key title accepts ordinary, unmapped and function keys");
  Check(!bbr::IsTitleStartKey(1) && !bbr::IsTitleStartKey(2) &&
        !bbr::IsTitleStartKey(0x10) && !bbr::IsTitleStartKey(0x11) &&
        !bbr::IsTitleStartKey(0x5B) && !bbr::IsTitleStartKey(256),
        "any-key policy excludes mouse, modifiers and invalid key codes");
  for(uint32_t count : {2u,3u,4u,11u}) {
    uint32_t choice=0;
    for(uint32_t step=0;step<count;++step) {
      choice=bbr::NextSpinnerChoice(choice,count);
      Check(choice==(step+1)%count,"every spinner choice advances and wraps exactly once");
    }
  }
  Check(bbr::NextSpinnerChoice(0,0)==0 && bbr::NextSpinnerChoice(0,1)==0 &&
        bbr::NextSpinnerChoice(100,3)==0,
        "empty, action and invalid spinner selections cannot overflow");
  bbr::SpinnerClickCycle cycle;
  Check(!cycle.Take(123),"keyboard-only spinner events have no mouse wrapping token");
  cycle.Arm(123);
  Check(!cycle.Take(456) && cycle.Take(123) && !cycle.Take(123),
        "mouse cycle token belongs to one widget and is consumed once");
  cycle.Arm(123);cycle.Clear();
  Check(!cycle.Take(123),"screen and popup transitions discard old cycle tokens");
  Check(bbr::ResolveRocketLabels(-1,false)==1 && bbr::ResolveRocketLabels(-1,true)==2,
        "automatic rocket labels follow physical controller presence");
  for(int preference=0;preference<3;++preference)
    Check(bbr::ResolveRocketLabels(preference,false)==preference &&
          bbr::ResolveRocketLabels(preference,true)==preference,
          "manual rocket-label choice wins over controller hot-plug");
  Check(bbr::ResolveRocketLabels(9,false)==1 && bbr::ResolveRocketLabels(-7,true)==2,
        "invalid rocket-label preferences safely use automatic mode");
  bbr::RocketLabelsEdit labels;
  Check(!labels.Save(),"saving unrelated settings does not disable automatic labels");
  labels.Change(2);labels.Cancel();
  Check(!labels.Save(),"cancelled label edits do not create a persistent override");
  labels.Change(2);labels.Change(0);
  Check(labels.Save()==0 && !labels.Save(),"saved manual label choice commits exactly once, including None");
  Check(bbr::IsModalUiScript("Popups\\Generic.lua") &&
        bbr::IsModalUiScript("Popups\\ResetOptions.lua"),
        "modal script loads preserve the underlying Settings selection bridge");
  Check(!bbr::IsModalUiScript("Options\\Options.lua") &&
        !bbr::IsModalUiScript("Options\\Main.lua") && !bbr::IsModalUiScript(""),
        "real screen changes clear old Settings widget references");
  Check(bbr::IsSongSelectScreen("Main\\ChooseSong.lua") &&
        bbr::IsSongSelectScreen("Main\\MpChooseSong.lua") &&
        !bbr::IsSongSelectScreen("Main\\MainMenu.lua"),"wheel routing is restricted to song lists");
  Check(bbr::IsControllerIcon(u"{A}") && bbr::IsControllerIcon(u"{DP}") &&
        bbr::IsControllerIcon(u"{RT}") && !bbr::IsControllerIcon(u"{STAR}") &&
        !bbr::IsControllerIcon(u"nn"),"only controller tokens are hidden, not art or text commands");
  bbr::SongWheel wheel;
  wheel.Add(120,1000);
  Check(wheel.Next(1000)==1 && wheel.Next(1200)==0,"one wheel notch produces exactly one Up action");
  wheel.Add(-120,1300);
  Check(wheel.Next(1300)==-1,"reverse wheel produces Down");
  wheel.Add(3600,1600);
  Check(wheel.Next(1600)==1 && wheel.Next(1601)==0 && wheel.Next(1750)==1 &&
        wheel.Next(1900)==1 && wheel.Next(2050)==0,"fast wheel bursts are bounded and paced");
  wheel.Add(360,2200);
  Check(wheel.Next(2700)==0,"old wheel motion expires instead of scrolling later");
  wheel.Add(60,3000);Check(wheel.Next(3000)==0,"partial wheel notch waits");
  wheel.Add(60,3010);Check(wheel.Next(3010)==1,"two half notches produce one action");
  Check(bbr::SongListTop(30,8,5,2)==2 && bbr::SongListTop(30,8,9,2)==2,
        "hovering a visible song keeps the list where it is");
  Check(bbr::SongListTop(30,8,1,2)==1 && bbr::SongListTop(30,8,10,2)==3,
        "a highlight above or below the window brings the list just far enough");
  Check(bbr::SongListTop(30,8,25,23)==22 && bbr::SongListTop(30,8,0,-1)==0,
        "the list never scrolls past either end");
  Check(bbr::SongListTop(5,8,4,2)==0 && bbr::SongListTop(0,8,0,3)==0,
        "short lists never scroll");
  for(auto [w,h] : {std::pair{1280.f,720.f},std::pair{1898.f,1070.f},std::pair{2560.f,1440.f}}) {
    auto at=[&](float x,float y){return bbr::SongScrollZone(bbr::ToMenuPoint(x*w/1280,y*h/720,w,h));};
    Check(at(640,90)==-1 && at(270,130)==-1 && at(640,460)==1 && at(1000,500)==1,
          "song list scroll zones sit over the title/first row and the last row/Rating boxes at any window size");
    Check(at(640,280)==0 && at(640,150)==0 && at(640,410)==0 && at(200,90)==0 && at(640,600)==0,
          "the middle rows and the area outside the zones only highlight");
  }
  bbr::PublishMenuWheel(120);bbr::ClearMenuMouse();
  Check(bbr::TakeMenuWheel()==0,"screen and focus changes discard queued wheel input");
  for(float scale : {1.f,1.25f,1.5f,2.f,3.f}) {
    auto p=bbr::ToMenuPoint(640*scale,360*scale,1280*scale,720*scale);
    Check(p.valid && p.x==320 && p.y==240,"mouse mapping is invariant across physical DPI/resolution scales");
  }
  auto letterbox=bbr::ToMenuPoint(640,400,1280,800);
  Check(letterbox.valid && letterbox.x==320 && letterbox.y==240,"16:10 letterbox maps UI centre");
  Check(!bbr::ToMenuPoint(100,20,1280,800).valid,"letterbox bars reject mouse hits");
  auto ultrawide=bbr::ToMenuPoint(1720,720,3440,1440);
  Check(ultrawide.valid && ultrawide.x==320 && ultrawide.y==240,"ultrawide pillarbox maps UI centre");
  Check(!bbr::ToMenuPoint(20,720,3440,1440).valid,"pillarbox bars reject mouse hits");
  auto cropped=bbr::ToMenuPoint(960,540,1920,1080,4.f/3.f);
  Check(cropped.valid && cropped.x==320 && cropped.y==240,"4:3 crop maps UI centre");
  Check(!bbr::ToMenuPoint(200,540,1920,1080,4.f/3.f).valid,"4:3 pillarbox bars reject mouse hits");
  auto cropped_corner=bbr::ToMenuPoint(240,0,1920,1080,4.f/3.f);
  Check(cropped_corner.valid && cropped_corner.x==0 && cropped_corner.y==0,"4:3 crop left edge is UI x=0");
  auto wide=bbr::ToMenuPoint(1260,540,2520,1080,21.f/9.f);
  Check(wide.valid && wide.x==320 && wide.y==240,"21:9 wide view maps UI centre");
  auto wide_band=bbr::ToMenuPoint(960,540,1920,1080,21.f/9.f);
  Check(wide_band.valid && wide_band.x==320 && std::fabs(wide_band.y-240.f)<0.01f,"21:9 band on a 16:9 screen maps UI centre");
  Check(!bbr::ToMenuPoint(960,50,1920,1080,21.f/9.f).valid,"21:9 letterbox bars reject mouse hits");
  auto wide_left=bbr::ToMenuPoint(300,0,2520,1080,21.f/9.f);
  Check(wide_left.valid && std::fabs(wide_left.x-(-106.6667f))<0.01f && wide_left.y==0,
        "21:9 keeps the UI at its own shape (16:9 edge at x=-106.67)");
  auto window43=bbr::ToMenuPoint(720,540,1440,1080,4.f/3.f);
  Check(window43.valid && window43.x==320 && window43.y==240,"4:3 window maps UI centre");
  {
    auto plan=bbr::PlanAspect(bbr::AspectRatio::k16x9,1080);
    Check(plan.guest_width==1920 && plan.guest_height==1080 && plan.window_width==1920 &&
          !plan.crop_x && !plan.crop_y,
          "16:9 plan keeps the original video mode and presenter defaults");
    plan=bbr::PlanAspect(bbr::AspectRatio::k4x3,1080);
    Check(plan.guest_width==1920 && plan.guest_height==1080 && plan.window_width==1440 &&
          plan.crop_x==4 && plan.crop_y==3,"4:3 keeps the 16:9 guest and crops on present");
    plan=bbr::PlanAspect(bbr::AspectRatio::k16x9,4000);
    Check(plan.guest_width<=4094 && plan.guest_height<=4094,"16:9 guest mode stays inside the 4095 limit");
    plan=bbr::PlanAspect(bbr::AspectRatio::k21x9,1080);
    Check(plan.guest_width==1920 && plan.guest_height==1080 && plan.window_width==2520 &&
          !plan.crop_x && plan.stretch_x==21 && plan.stretch_y==9 &&
          std::fabs(bbr::WideAspect(plan)-21.f/9.f)<1e-6f,"21:9 keeps the 16:9 guest and stretches on present");
    plan=bbr::PlanAspect(bbr::AspectRatio::k32x9,1440);
    Check(plan.guest_width==2560 && plan.window_width==5120 && plan.stretch_x==32 && plan.stretch_y==9,
          "32:9 keeps the 16:9 guest and stretches on present");
    Check(bbr::WideAspect(bbr::PlanAspect(bbr::AspectRatio::k16x9,720))==0.f &&
          bbr::WideAspect(bbr::PlanAspect(bbr::AspectRatio::k4x3,720))==0.f,"16:9 and 4:3 are not widened");
    Check(bbr::MenuAspect(21.f/9.f)==16.f/9.f && bbr::MenuAspect(4.f/3.f)==4.f/3.f,
          "menus keep 16:9 in a wide picture and the 4:3 crop");
    Check(bbr::ParseAspectRatio("bogus")==bbr::AspectRatio::k16x9 &&
          bbr::ParseAspectRatio("16:10")==bbr::AspectRatio::k16x9 &&
          bbr::ParseAspectRatio("21:9")==bbr::AspectRatio::k21x9 &&
          bbr::ParseAspectRatio("32:9")==bbr::AspectRatio::k32x9 &&
          bbr::ParseAspectRatio("4:3")==bbr::AspectRatio::k4x3,"aspect setting parses with a 16:9 fallback");
    Check(bbr::ChooseGpuBackend("auto",true)=="d3d12" && bbr::ChooseGpuBackend("auto",false)=="vulkan" &&
          bbr::ChooseGpuBackend("bogus",false)=="vulkan" && bbr::ChooseGpuBackend("d3d12",false)=="d3d12" &&
          bbr::ChooseGpuBackend("vulkan",true)=="vulkan","graphics API is D3D12, Vulkan without D3D12, or forced");
    Check(bbr::ChooseRenderer("classic","d3d12","",false).plugin=="xenos" &&
          bbr::ChooseRenderer("bogus","d3d12","",false).plugin=="xenos" &&
          bbr::ChooseRenderer("native","d3d12","",false).plugin=="native" &&
          bbr::ChooseRenderer("native","vulkan","",false).plugin=="xenos" &&
          bbr::ChooseRenderer("native","d3d12","missing",false).plugin=="xenos" &&
          bbr::ChooseRenderer("native","d3d12","",true).plugin=="xenos" &&
          bbr::ChooseRenderer("native","d3d12","",true).reason.size()>0,
          "native renderer only on D3D12, when shipped, and not when it keeps failing");
    {
      const auto cache=std::filesystem::temp_directory_path()/"bbr-startup-guard-test";
      std::filesystem::remove_all(cache);
      const auto start=[&](bool native) {  // One start of the game, up to its first frame.
        bbr::boot_completed=false; bbr::boot_frames=0; bbr::boot_native=native;
        bbr::boot_window_frames=0; bbr::boot_first_window_frame_ms=0;
        const auto removed=bbr::BeginStartupGuard(cache);
        const int failed=bbr::NativeStartsFailed("v1");
        if(native) bbr::SetNativeStartsFailed("v1",failed+1);
        return std::pair(removed,failed);
      };
      const bool first=start(true)==std::pair(std::intmax_t(-1),0);
      std::filesystem::create_directories(cache/"shaders");
      std::ofstream(cache/"shaders"/"a.bin")<<"x";
      bbr::CompleteStartupGuardOnExit(10000);  // Closed before anything was drawn.
      const auto second=start(true);
      Check(first && second.first==2 && second.second==1 && !std::filesystem::exists(cache/"shaders"),
            "a start that did not finish clears the saved shaders and is counted");
      for(int i=0;i<200;++i) bbr::CountWindowFrame(1000+i*5);  // 200 window frames in 1 s.
      bbr::CompleteStartupGuardOnExit(2000);
      Check(start(true).second==2,"closing the window within 2 s of its first frame is still a failed start");
      for(int i=0;i<30;++i) bbr::CountWindowFrame(1000+i*100);  // The intro, before the game's frame loop.
      bbr::CompleteStartupGuardOnExit(3500);
      Check(start(true)==std::pair(std::intmax_t(-1),0),"closing the game during the intro is not a failed start");
      bbr::boot_frames=30;
      bbr::CompleteStartupGuardOnExit(0);
      Check(start(true)==std::pair(std::intmax_t(-1),0),"closing the game once it draws is not a failed start");
      start(true); start(true);
      Check(start(false).second==bbr::kMaxNativeStartFailures && bbr::NativeStartsFailed("v2")==0,
            "three failed starts in a row stop Plume, for this version only");
      bbr::CompleteStartupGuard();
      Check(start(false)==std::pair(std::intmax_t(-1),bbr::kMaxNativeStartFailures),
            "a good start with classic does not bring Plume back in the same version");
      std::filesystem::remove_all(cache);
      const auto known=[](const std::string& k){return k=="vsync"||k=="bbr_renderer";};
      Check(bbr::UnknownConfigLines("# c\r\nvsync = true\r\nrender_target_path_d3d12 = \"rtv\"\r\n[t]\r\nbbr_renderer = \"classic\"\r\n",
                                    "vsync = false\n",known)=="render_target_path_d3d12 = \"rtv\"\n" &&
            bbr::UnknownConfigLines("x = 1\n","x = 2\n",known).empty() &&
            bbr::ConfigLineKey("  a_b  = 3")=="a_b" && bbr::ConfigLineKey("# a = 1").empty(),
            "a config save keeps the other renderer plugin's settings");
      Check(!bbr::StartupIsOver(299,4.9) && bbr::StartupIsOver(300,4.9) && bbr::StartupIsOver(60,5.0) &&
            !bbr::StartupIsOver(29,60.0),"start-up ends after 300 frames, or 5 seconds on a slow PC");
    }
#ifdef _WIN32
    Check(bbr::WindowsBuildNumber()>=10240 &&
          bbr::NativeRendererProblem(1)=="it needs Windows 10 version 2004 (build 19041) or later",
          "the real Windows build is read; before build 19041 (test value 1) native is not used");
#endif
  }
  {
    for(const bool plume:{true,false}) {
      Check(bbr::NormalizeRenderScale(1,plume)==1 && bbr::NormalizeRenderScale(2,plume)==2 &&
            bbr::NormalizeRenderScale(3,plume)==3,"render scale keeps 1x, 2x and 3x");
      Check(bbr::NormalizeRenderScale(0,plume)==1 && bbr::NormalizeRenderScale(7,plume)==1 &&
            bbr::NormalizeRenderScale(-4,plume)==1 && bbr::NormalizeRenderScale(1.5,plume)==1 &&
            bbr::NormalizeRenderScale(0.5,plume)==1,
            "old Auto (0) and invalid render scales become 1x");
    }
    Check(bbr::NormalizeRenderScale(0.75,true)==0.75 && bbr::NormalizeRenderScale(0.75,false)==1,
          "0.75x is kept with Plume and is 1x with Classic");
    Check(bbr::SdkResolutionScale(0.75)==1 && bbr::SdkResolutionScale(1)==1 && bbr::SdkResolutionScale(3)==3,
          "the SDK's resolution scale is a whole multiple");
    const auto* plume_scale_row=bbr::GraphicsRowFor(5,true);
    Check(plume_scale_row && plume_scale_row->count==4 &&
          bbr::ChoiceIndex(*plume_scale_row,"0.750000")==0 && bbr::ChoiceIndex(*plume_scale_row,"1.000000")==1 &&
          bbr::ChoiceIndex(*plume_scale_row,"3")==3 && bbr::ChoiceIndex(*plume_scale_row,"0")==1 &&
          bbr::ChoiceIndex(*plume_scale_row,"x")==1 && plume_scale_row->choices[0].text_id==bbr::text::k075x &&
          bbr::GraphicsRowFor(6,true)==bbr::GraphicsRowFor(6,false),
          "with Plume, Render Scale starts at 0.75x; the default stays 1x");
    const auto* limit_row=bbr::GraphicsRowFor(4,false);
    const auto* scale_row=bbr::GraphicsRowFor(5,false);
    const auto* upscale_row=bbr::GraphicsRowFor(6,false);
    const auto* aa_row=bbr::GraphicsRowFor(7,false);
    const auto* filter_row=bbr::GraphicsRowFor(8,false);
    const auto* aspect_row=bbr::GraphicsRowFor(9,false);
    const auto* low_row=bbr::GraphicsRowFor(10,false);
    Check(limit_row && scale_row && upscale_row && aa_row && filter_row && aspect_row && low_row &&
          !bbr::GraphicsRowFor(3,false) && !bbr::GraphicsRowFor(bbr::kGraphicsResetRow,false),
          "Settings rows 4-10 are the graphics rows; Show FPS and Reset are not");
    Check(std::string(low_row->setting)=="bbr_low_effects" && low_row->count==2 &&
          low_row->choices[0].text_id==bbr::text::kOff && low_row->choices[1].text_id==bbr::text::kOn &&
          bbr::ChoiceIndex(*low_row,"false")==0 && bbr::ChoiceIndex(*low_row,"true")==1 &&
          bbr::ChoiceIndex(*low_row,"maybe")==0,
          "Low Effects offers Off (default) and On");
    Check(bbr::GraphicsRowShown(bbr::kLowEffectsRow,true) && !bbr::GraphicsRowShown(bbr::kLowEffectsRow,false) &&
          bbr::GraphicsRowShown(9,false) && bbr::GraphicsRowShown(bbr::kGraphicsResetRow,false),
          "Low Effects is shown only with Plume");
    Check(std::string(limit_row->setting)=="frame_rate_limit" && limit_row->count==7 &&
          bbr::ChoiceIndex(*limit_row,"60")==0 && bbr::ChoiceIndex(*limit_row,"90")==1 &&
          bbr::ChoiceIndex(*limit_row,"120")==2 && bbr::ChoiceIndex(*limit_row,"180")==3 &&
          bbr::ChoiceIndex(*limit_row,"240")==4 && bbr::ChoiceIndex(*limit_row,"-1")==5 &&
          bbr::ChoiceIndex(*limit_row,"0")==6 && bbr::ChoiceIndex(*limit_row,"144")==0,
          "Frame Rate offers 60/90/120/180/240, Display and Unlimited; others show 60");
    Check(bbr::DisplayChoiceText(100)=="Display (100)" && bbr::DisplayChoiceText(0)=="Display" &&
          bbr::DisplayChoiceText(1)=="Display","Display shows the refresh rate when it is known");
    Check(bbr::RunSetupRowY(206.f)==236.f && bbr::RunSetupRowY(0.f)==bbr::kRunSetupFallbackY &&
          bbr::RunSetupRowY(-1000.f)==bbr::kRunSetupFallbackY,"Run Setup sits one row below Help");
    Check(bbr::CheckUpdatesRowY(206.f)==266.f,"Check for Updates sits one row below Run Setup");
    Check(std::string(aspect_row->setting)=="bbr_aspect_ratio" && aspect_row->count==4,
          "the Aspect Ratio row offers 16:9, 4:3, 21:9 and 32:9");
    Check(bbr::ChoiceIndex(*aspect_row,"16:9")==0 && bbr::ChoiceIndex(*aspect_row,"4:3")==1 &&
          bbr::ChoiceIndex(*aspect_row,"21:9")==2 && bbr::ChoiceIndex(*aspect_row,"32:9")==3 &&
          bbr::ChoiceIndex(*aspect_row,"16:10")==0,"aspect choices fall back to 16:9");
    Check(std::string(scale_row->setting)=="bbr_render_scale" &&
          std::string(upscale_row->setting)=="present_effect" &&
          std::string(aa_row->setting)=="swap_post_effect" &&
          std::string(filter_row->setting)=="anisotropic_override",
          "graphics rows drive the expected settings");
    Check(bbr::ChoiceIndex(*upscale_row,"fsr")==1 && bbr::ChoiceIndex(*upscale_row,"cas")==2 &&
          bbr::ChoiceIndex(*upscale_row,"fsr3")==0 &&
          bbr::ChoiceIndex(*aa_row,"fxaa_extreme")==2,
          "string choices map saved values, unknown values show the first entry");
    Check(bbr::ChoiceIndex(*filter_row,"5")==4 && bbr::ChoiceIndex(*filter_row,"-1")==0 &&
          bbr::ChoiceIndex(*filter_row,"1")==0 && bbr::ChoiceIndex(*scale_row,"2")==1 &&
          bbr::ChoiceIndex(*scale_row,"0")==0 && bbr::ChoiceIndex(*scale_row,"0.750000")==0 && bbr::ChoiceIndex(*scale_row,"2.000000")==1 && scale_row->count==3 && bbr::ChoiceIndex(*scale_row,"03")==2,
          "numeric choices compare by value, unlisted values show the first entry");
    bool choices_fit=true, first_choice_is_default=true;
    for(const auto& row:bbr::kGraphicsRows) {
      choices_fit &= row.count>=2 && row.count<=row.choices.size();
      for(uint32_t i=0;i<row.count;++i) choices_fit &= row.choices[i].value && row.choices[i].text_id;
      bool found=false;
      for(const auto& setting:bbr::kGraphicsDefaults) {
        if(std::string(setting.name)==row.setting) {
          found=true;
          first_choice_is_default &= bbr::ChoiceIndex(row,setting.value)==0;
        }
      }
      first_choice_is_default &= found;
    }
    Check(choices_fit,"every graphics row has 2-7 labelled choices");
    Check(first_choice_is_default,"each row's first choice is its default");
    {
      // Labels are appended to the language files in PcStrings.txt order from 0x11D.
      std::ifstream strings(std::string(BBR_SOURCE_DIR)+"/setup/PcStrings.txt");
      std::vector<std::string> keys; std::string line;
      while(std::getline(strings,line)) {
        if(!line.empty() && line.back()=='\r') line.pop_back();
        std::string key=line.substr(0,line.find('='));
        while(!key.empty() && key.back()==' ') key.pop_back();
        keys.push_back(key);
      }
      auto key_for=[&](uint32_t id){ return id>=0x11D && id-0x11D<keys.size() ? keys[id-0x11D] : std::string(); };
      Check(key_for(bbr::text::kRenderScale)=="IDS_PC_RENDER_SCALE" &&
            key_for(bbr::text::kUpscaling)=="IDS_PC_UPSCALING" &&
            key_for(bbr::text::kAntiAliasing)=="IDS_PC_ANTI_ALIASING" &&
            key_for(bbr::text::kTextureFilter)=="IDS_PC_TEXTURE_FILTER" &&
            key_for(bbr::text::kFsr)=="IDS_PC_FSR" && key_for(bbr::text::k16x)=="IDS_PC_SCALE_16X" &&
            key_for(bbr::text::kAspectRatio)=="IDS_PC_ASPECT_RATIO" &&
            key_for(bbr::text::kAspect4x3)=="IDS_PC_ASPECT_4X3" &&
            key_for(bbr::text::kRunSetup)=="IDS_PC_RUN_SETUP" &&
            key_for(bbr::text::kCheckUpdates)=="IDS_PC_CHECK_UPDATES" &&
            key_for(bbr::text::kSelectMusic)=="IDS_PC_SELECT_MUSIC" &&
            key_for(bbr::text::kFrameRate)=="IDS_PC_FRAME_RATE" &&
            key_for(bbr::text::kFrameMonitor)=="IDS_PC_FRAME_MONITOR" &&
            key_for(bbr::text::kFrameUnlimited)=="IDS_PC_FRAME_UNLIMITED" &&
            key_for(bbr::text::kFrame60)=="IDS_PC_FRAME_60" &&
            key_for(bbr::text::kFrame120)=="IDS_PC_FRAME_120" &&
            key_for(bbr::text::kFrame90)=="IDS_PC_FRAME_90" &&
            key_for(bbr::text::kFrame180)=="IDS_PC_FRAME_180" &&
            key_for(bbr::text::kFrame240)=="IDS_PC_FRAME_240" &&
            key_for(bbr::text::kLowEffects)=="IDS_PC_LOW_EFFECTS" &&
            key_for(bbr::text::kLowEffectsHelp)=="IDS_PC_LOW_EFFECTS_HELP" &&
            key_for(bbr::text::k075x)=="IDS_PC_SCALE_075X" &&
            std::find(keys.begin(),keys.end(),std::string(bbr::kGraphicsTitleKey))!=keys.end(),
            "graphics label IDs match their lines in PcStrings.txt");
    }
    {
      std::string chunk="..IDS_OPTIONS..IDS_OPTION..IDS_OPTIONS";
      std::vector<uint8_t> bytes(chunk.begin(),chunk.end());
      Check(bbr::ReplaceSameLength(bytes,bbr::kSettingsTitleKey,bbr::kGraphicsTitleKey)==2 &&
            std::string(bytes.begin(),bytes.end())=="..IDS_PCGRAPH..IDS_OPTION..IDS_PCGRAPH",
            "Graphics page swaps only whole Settings title keys");
    }
    for(const bool plume:{true,false}) {
      bool rows_ordered=true;
      float previous=-1.f;
      for(uint32_t row=0;row<bbr::kSettingsRowCount;++row) {
        if(!bbr::GraphicsRowShown(row,plume)) continue;
        const float y=bbr::SettingsRowY(row,plume);
        if(previous>=0.f) rows_ordered &= y-previous>=26.f && y-previous<=30.f;  // no gap
        previous=y;
      }
      Check(rows_ordered && bbr::SettingsRowY(0,plume)>=80.f && previous+26.f<=430.f,
            plume ? "twelve Graphics page rows stay apart and inside the 640x480 menu"
                  : "without Low Effects the eleven rows close up, as before");
    }
    Check(bbr::SettingsRowY(bbr::kGraphicsResetRow,false)==116.f+28.f*10.f,
          "with Classic the rows sit where they did before Low Effects");
    bool render_default=false, effect_default=false;
    for(const auto& setting:bbr::kGraphicsDefaults) {
      render_default |= std::string(setting.name)=="bbr_render_scale" && std::string(setting.value)=="1";
      effect_default |= std::string(setting.name)=="present_effect" && std::string(setting.value)=="bilinear";
    }
    Check(render_default && effect_default,"low-end defaults use 1x and bilinear");
  }
  bbr::PublishMenuMouse({10,20,true},true);
  bbr::PublishMenuMouse({11,21,true},false);
  auto mouse=bbr::TakeMenuMouse();
  Check(mouse.click && mouse.point.x==11 && !bbr::TakeMenuMouse().dirty,"mouse click survives movement and is consumed once");
  bbr::PublishMenuMouse({10,20,true},true);bbr::ClearMenuMouse();
  Check(!bbr::TakeMenuMouse().click && !bbr::mouse_menu_active.load(),"screen/focus change clears pending menu clicks");
  for (const auto* shortcut : {"F3", "F4", "F7", "Backtick"}) {
    int invoked = 0;
    const auto bind_name = std::string("bbr_test_runtime_shortcut_") + shortcut;
    rex::ui::RegisterBind(bind_name, shortcut, "Test only", [&] { ++invoked; });
    auto event = Key(static_cast<uint16_t>(rex::ui::ParseVirtualKey(shortcut)));
    Check(!bbr::DispatchRuntimeShortcut(event) && invoked == 0,
          "runtime overlay shortcut never reaches its callback");
    rex::ui::UnregisterBind(bind_name);
  }
  bbr::KeyboardState state;
  for (auto bind : bbr::keyboard_bindings) {
    state.Clear(); state.Set(bind.key, true);
    Check(state.Poll() == bind.button, "requested key/button mapping");
    state.Set(bind.key, false); Check(state.Poll() == 0, "mapped button releases");
  }
  state.Clear(); state.Set('E', true); state.Set(1, true); state.Poll(); state.Set('E', false);
  Check(state.Poll() == 0x1000, "releasing E keeps held left-click A");
  state.Set(1, false); Check(state.Poll() == 0, "last A alias releases");
  state.Clear(); state.Set('X', true); state.Set('X', false);
  Check(state.Poll() == 0x4000 && state.Poll() == 0, "short tap survives one guest poll only");
  state.Set('W', true); state.Set('E', true);
  Check(state.Poll() == 0x1001, "direction plus face-button chord");
  state.Clear(); Check(state.Poll() == 0, "clear drops held and pending input");
  for (auto screen : {"Ingame\\Hud.lua", "Ingame\\Hud_2p.lua", "Ingame\\Hud_Casual.lua",
                      "Ingame\\Hud_Visualiser.lua", "Ingame\\GetReady.lua", "Ingame\\GetReady_2p.lua"})
    Check(bbr::IsGameplayScreen(screen), "playing/countdown screen enables Esc Start");
  for (auto screen : {"Main\\MainMenu.lua", "Ingame\\Pause.lua", "Ingame\\GameOver.lua",
                      "Ingame\\RetryMenu_2p.lua", "Options\\Options.lua", "Popups\\TheCustomPopup.lua"})
    Check(!bbr::IsGameplayScreen(screen), "menus/results/popups keep Esc Back");
  state.Set(0x1B, true, true);
  Check(state.Poll() == 0x10, "Esc sends only Start during gameplay");
  state.Set(0x1B, true, false);
  Check(state.Poll() == 0x10, "held Esc does not change meaning after pause opens");
  state.Set(0x1B, false, false);
  Check(state.Poll() == 0, "Esc releases original Start after screen transition");
  state.Set(0x1B, true, false);
  Check(state.Poll() == 0x2000, "next Esc press sends Back in the pause menu");
  state.Set(0x1B, false, true);
  Check(state.Poll() == 0, "Back releases even when gameplay resumes before key-up");
  state.Set(0x1B, true, true); state.Set(0x0D, true); state.Poll(); state.Set(0x1B, false);
  Check(state.Poll() == 0x10, "Enter remains held after gameplay Esc releases");
  state.Clear(); state.Set('W', true); state.Set(0x26, true); state.Poll(); state.Set('W', false);
  Check(state.Poll() == 1, "arrow alias remains held after W releases");
  state.Set(0x26, false); Check(state.Poll() == 0, "final direction alias releases");
  state.Clear(); state.Set(0x20,true,true);
  Check(state.Poll()==0 && state.PollRightTrigger()==255,
        "gameplay Space presses right trigger, never Start");
  state.Set(0x20,true,false);
  Check(state.Poll()==0 && state.PollRightTrigger()==255,
        "held Bonus Run Space retains trigger after pause opens");
  state.Set(0x20,false,false);
  Check(state.Poll()==0 && state.PollRightTrigger()==0,
        "Bonus Run releases original trigger across screen transition");
  state.Set(0x20,true,false);
  Check(state.Poll()==0x10 && state.PollRightTrigger()==0,
        "Space remains Start in menus");
  state.Set(0x20,true,true);
  Check(state.Poll()==0x10 && state.PollRightTrigger()==0,
        "held menu Space never activates Bonus Run after gameplay starts");
  state.Set(0x20,false,true);
  Check(state.Poll()==0 && state.PollRightTrigger()==0,"menu Space releases Start");
  state.Set(0x20,true,true);state.Set(0x20,false,true);
  Check(state.Poll()==0 && state.PollRightTrigger()==255 && state.PollRightTrigger()==0,
        "short Space tap survives exactly one trigger poll");
  state.Set(0x20,true,true);state.Clear();
  Check(state.Poll()==0 && state.PollRightTrigger()==0,"clear drops held and pending trigger");

  BbrKeyboardDriver driver; rex::ui::UISetupEvent focus;
  bool allowed = true;
  driver.set_is_active_callback([&] { return allowed; }); driver.OnGotFocus(focus);
  auto e = Key('E'); driver.OnKeyDown(e); Check(Poll(driver) == 0x1000, "driver sends A");
  driver.OnLostFocus(focus); Check(Poll(driver) == 0, "focus loss releases input");
  driver.OnGotFocus(focus); Check(Poll(driver) == 0, "focus regain has no stale input");
  driver.OnKeyDown(e); allowed = false; Check(Poll(driver) == 0, "overlay capture blocks input");
  allowed = true; Check(Poll(driver) == 0, "overlay close has no stale input");
  auto repeat = Key('E', true); driver.OnKeyDown(repeat);
  Check(Poll(driver) == 0, "OS repeat after capture does not retrigger");
  auto alt_enter = Key(0x0D, false, true); driver.OnKeyDown(alt_enter);
  Check(Poll(driver) == 0, "system shortcut does not press Start");
  rex::input::X_INPUT_KEYSTROKE stroke{};
  auto escape = Key(0x1B);
  bbr::gameplay_screen_active.store(true); driver.OnKeyDown(escape);
  Check(Poll(driver) == 0x10 && driver.GetKeystroke(0, 0, &stroke) == 0 && stroke.virtual_key == 0x5814,
        "driver emits Xbox Start for gameplay Esc");
  bbr::gameplay_screen_active.store(false); driver.OnKeyUp(escape);
  Check(Poll(driver) == 0 && driver.GetKeystroke(0, 0, &stroke) == 0 && stroke.virtual_key == 0x5814 && stroke.flags == 2,
        "driver releases Start after entering pause menu");
  driver.OnKeyDown(escape);
  Check(Poll(driver) == 0x2000 && driver.GetKeystroke(0, 0, &stroke) == 0 && stroke.virtual_key == 0x5801,
        "driver emits Xbox Back for menu Esc");
  driver.OnKeyUp(escape); Poll(driver); driver.GetKeystroke(0, 0, &stroke);
  for (bool gameplay : {false,true}) for (auto bind : bbr::keyboard_bindings) {
    if ((bind.key < 0x25 || bind.key > 0x28) &&
        bind.key!='W' && bind.key!='S' && bind.key!='A' && bind.key!='D') continue;
    bbr::gameplay_screen_active.store(gameplay);
    auto arrow = Key(bind.key);
    driver.OnKeyDown(arrow);
    Check(Poll(driver) == bind.button && driver.GetKeystroke(0, 0, &stroke) == 0 &&
          stroke.virtual_key == bind.pad_key && stroke.flags == 1,
          "WASD/arrow keys emit D-pad state and keystroke in menus and gameplay");
    driver.OnKeyUp(arrow);
    Check(Poll(driver) == 0 && driver.GetKeystroke(0, 0, &stroke) == 0 &&
          stroke.virtual_key == bind.pad_key && stroke.flags == 2,
          "WASD/arrow keys release D-pad state and keystroke");
  }
  auto space = Key(0x20);
  rex::input::X_INPUT_STATE bonus_state{};
  driver.OnKeyDown(space);driver.GetState(0,&bonus_state);
  Check(bonus_state.gamepad.right_trigger==255 && bonus_state.gamepad.left_trigger==0 &&
        bonus_state.gamepad.buttons==0 && driver.GetKeystroke(0,0,&stroke)==0 &&
        stroke.virtual_key==0x5807 && stroke.flags==1,
        "driver emits right-trigger state/keystroke for gameplay Space, not Start");
  const auto bonus_packet=bonus_state.packet_number;
  bbr::gameplay_screen_active.store(false);driver.OnKeyUp(space);driver.GetState(0,&bonus_state);
  Check(bonus_state.gamepad.right_trigger==0 && bonus_state.gamepad.buttons==0 &&
        bonus_state.packet_number!=bonus_packet && driver.GetKeystroke(0,0,&stroke)==0 &&
        stroke.virtual_key==0x5807 && stroke.flags==2,
        "trigger release updates packet and keystroke after pause transition");
  driver.OnKeyDown(space);driver.GetState(0,&bonus_state);
  Check(bonus_state.gamepad.buttons==0x10 && bonus_state.gamepad.right_trigger==0 &&
        driver.GetKeystroke(0,0,&stroke)==0 && stroke.virtual_key==0x5814,
        "menu Space still emits Start without a trigger");
  driver.OnKeyUp(space);Poll(driver);driver.GetKeystroke(0,0,&stroke);
  bbr::gameplay_screen_active.store(true);driver.OnKeyDown(space);driver.GetState(0,&bonus_state);
  driver.OnLostFocus(focus);driver.GetState(0,&bonus_state);
  Check(bonus_state.gamepad.buttons==0 && bonus_state.gamepad.right_trigger==0,
        "focus loss releases Bonus Run trigger");
  driver.OnGotFocus(focus);driver.OnKeyDown(space);allowed=false;driver.GetState(0,&bonus_state);
  Check(bonus_state.gamepad.buttons==0 && bonus_state.gamepad.right_trigger==0,
        "overlay capture releases Bonus Run trigger");
  allowed=true;bbr::gameplay_screen_active.store(false);
  for(uint16_t key : {uint16_t('Q'),uint16_t('E'),uint16_t('W'),uint16_t(0x1B),
                     uint16_t(0x26),uint16_t(0xBA),uint16_t(0x70),uint16_t(0x20)}) {
    bbr::title_screen_active.store(true);
    auto title_key=Key(key);driver.OnKeyDown(title_key);
    Check(Poll(driver)==0x10 && driver.GetKeystroke(0,0,&stroke)==0 &&
          stroke.virtual_key==0x5814 && stroke.flags==1,
          "ordinary or mapped title key emits only Xbox Start");
    bbr::title_screen_active.store(false);driver.OnKeyDown(title_key);
    Check(Poll(driver)==0x10 && driver.GetKeystroke(0,0,&stroke)==X_ERROR_EMPTY,
          "held title key keeps Start without selecting or backing out of main menu");
    driver.OnKeyUp(title_key);
    Check(Poll(driver)==0 && driver.GetKeystroke(0,0,&stroke)==0 &&
          stroke.virtual_key==0x5814 && stroke.flags==2,
          "title key releases original Start after screen transition");
  }
  auto q=Key('Q');driver.OnKeyDown(q);
  Check(Poll(driver)==0 && driver.GetKeystroke(0,0,&stroke)==X_ERROR_EMPTY,
        "unmapped keys do not become Start outside the title screen");
  driver.OnKeyUp(q);
  bbr::title_screen_active.store(true);bbr::physical_controller_connected.store(true);
  driver.OnKeyDown(q);
  Check(Poll(driver)==0,"connected controller retains original title input policy");
  driver.OnKeyUp(q);
  bbr::physical_controller_connected.store(false);
  auto shift=Key(0x10);driver.OnKeyDown(shift);driver.OnKeyDown(alt_enter);
  Check(Poll(driver)==0,"title any-key mode does not hijack modifier/system shortcuts");
  driver.OnKeyUp(shift);
  allowed=false;driver.OnKeyDown(q);allowed=true;
  Check(Poll(driver)==0,"title any-key mode respects overlay/input capture");
  bbr::title_screen_active.store(false);
  driver.OnKeyDown(e); driver.OnKeyUp(e);
  Check(driver.GetKeystroke(0, 0, &stroke) == 0 && stroke.virtual_key == 0x5800 && stroke.flags == 1,
        "Xbox A key-down event");
  Check(driver.GetKeystroke(0, 0, &stroke) == 0 && stroke.flags == 2, "Xbox A key-up event");
  rex::ui::MouseEvent right(nullptr, rex::ui::MouseEvent::Button::kRight, 10, 10);
  driver.OnMouseDown(right); Check((Poll(driver) & 0x2000) != 0, "right-click sends B");
  driver.OnMouseUp(right); Check(Poll(driver) == 0, "right-click releases");

  rex::input::InputSystem system(nullptr);
  system.AddDriver(std::make_unique<PhysicalPad>());
  auto keyboard = std::make_unique<BbrKeyboardDriver>();
  keyboard->OnGotFocus(focus); keyboard->OnKeyDown(e);
  system.AddDriver(std::move(keyboard));
  rex::input::X_INPUT_STATE merged{}; system.GetState(0, &merged);
  Check(merged.gamepad.buttons == 0x9000, "installed runtime merges controller and keyboard");
  Check(system.GetKeystroke(0, 0, &stroke) == 0 && stroke.virtual_key == 0x5800,
        "idle controller does not swallow keyboard keystrokes");
  rex::input::InputSystem bonus_system(nullptr);
  bonus_system.AddDriver(std::make_unique<PhysicalPad>());
  auto bonus_keyboard=std::make_unique<BbrKeyboardDriver>();
  bonus_keyboard->OnGotFocus(focus);bbr::gameplay_screen_active.store(true);
  bonus_keyboard->OnKeyDown(space);bonus_system.AddDriver(std::move(bonus_keyboard));
  bonus_system.GetState(0,&merged);
  Check(merged.gamepad.buttons==0x8000 && merged.gamepad.right_trigger==255,
        "runtime merges keyboard Bonus Run trigger with physical controller buttons");
  bbr::gameplay_screen_active.store(false);
  rex::input::InputSystem two_players(nullptr);
  auto first = std::make_unique<BbrKeyboardDriver>();
  auto second = std::make_unique<BbrKeyboardDriver>(1, true);
  first->OnGotFocus(focus); second->OnGotFocus(focus);
  first->OnKeyDown(e); second->OnKeyDown(e);
  auto n = Key('N'); first->OnKeyDown(n); second->OnKeyDown(n);
  auto* second_pad = second.get();
  two_players.AddDriver(std::move(first)); two_players.AddDriver(std::move(second));
  two_players.GetState(0, &merged);
  Check(merged.gamepad.buttons == 0x1000, "player-one state excludes player-two buttons");
  two_players.GetState(1, &merged);
  Check(merged.gamepad.buttons == 0x4000, "player-two state excludes player-one buttons");
  Check(two_players.GetKeystroke(1, 0, &stroke) == 0 && stroke.user_index == 1 && stroke.virtual_key == 0x5802,
        "player-two keystroke carries independent user index");
  auto unplug = Key('P'); second_pad->OnKeyDown(unplug);
  rex::input::X_INPUT_CAPABILITIES caps{};
  Check(two_players.GetCapabilities(1, 0, &caps) == X_ERROR_DEVICE_NOT_CONNECTED &&
        two_players.GetState(1, &merged) == X_ERROR_DEVICE_NOT_CONNECTED,
        "diagnostic second-pad disconnect removes its capabilities and input");
  second_pad->OnKeyDown(unplug);
  two_players.GetState(1, &merged);
  Check(merged.gamepad.buttons == 0, "second-pad reconnect has no stale held buttons");
  std::cout << "SUCCESS: keyboard/mouse state and runtime integration checks passed" << std::endl;
  std::ofstream("bbr-input-tests.passed") << "All mapping, focus, overlay and runtime merge checks passed.\n";
 } catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
