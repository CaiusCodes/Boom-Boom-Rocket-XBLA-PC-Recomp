using System;
using System.Drawing;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;

namespace Bbr.Setup {
    internal sealed class ImportForm : Form {
        sealed class PackageChoice {
            internal string Path;
            public override string ToString(){return System.IO.Path.GetFileName(Path)+" — "+System.IO.Path.GetDirectoryName(Path);}
        }
        readonly PortableGame game;
        readonly bool manage;
        readonly bool dlcOnly;
        // First-launch / Run Setup window: 114px taller for the Extras section.
        const int ExtrasHeight=800,Shift=ExtrasHeight-686;
        // Run Setup from the game's Settings: the first-launch window for an
        // installed game, so the package can be re-imported and Extras chosen.
        readonly bool rerun;
        readonly string initialInput;
        readonly Label status=new Label();
        readonly ImportProgress progress=new ImportProgress();
        readonly ListBox choices=new ListBox();
        readonly Button file=new LauncherButton(LauncherTheme.Cyan,false),dlc=new LauncherButton(LauncherTheme.Cyan,false),skipDlc=new LauncherButton(LauncherTheme.Muted,false),cancel=new LauncherButton(LauncherTheme.Muted,false);
        readonly Label selectedDlc=new Label();
        readonly Button play=new LauncherButton(LauncherTheme.Pink,true);
        readonly ExtraToggle fullscreen=new ExtraToggle("Start in fullscreen","Switch any time in Help & Options > Graphics."),
            desktopShortcut=new ExtraToggle("Create desktop shortcut","Adds a Boom Boom Rocket icon to your desktop that opens this folder's game.");
        // "Keep saves in another folder" row: tick box, Choose folder, and a line
        // that always says where the saves actually are.
        readonly ExtraToggle keepSaves=new ExtraToggle("Keep saves and user data in another folder","");
        readonly Button saveFolder=new LauncherButton(LauncherTheme.Muted,false);
        bool updatingSaveFolder;
        // Set when the player picks a save folder; applied when Play is clicked.
        // An empty string means "back to the default folder".
        string pendingUserData;
        // Shown instead of the usual ready text, e.g. when the save folder is missing.
        internal string Notice;
        // Download Content: the game, still open behind this window until a package is chosen.
        internal Process RunningGame;
        bool GameOpen{get{try{return RunningGame!=null&&!RunningGame.HasExited;}catch(InvalidOperationException){return false;}}}
        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
        string pendingDlc;
        CancellationTokenSource cancellation;
        bool busy,closeRequested,choiceDlc;
        // Unscaled 96 DPI client size, and how much the layout is scaled from it.
        // Windows caps a window taller than the screen, so the real scale is kept here.
        Size designClient;float layoutScale=1f;
        internal ImportForm(PortableGame game,bool manage,string input,bool dlcOnly=false,bool rerun=false) {
            this.game=game;this.manage=manage;this.dlcOnly=dlcOnly;this.rerun=rerun;initialInput=input;
            SuspendLayout();AutoScaleDimensions=new SizeF(96,96);AutoScaleMode=AutoScaleMode.Dpi;
            Text=dlcOnly?"Boom Boom Rocket — Import DLC":manage?"Boom Boom Rocket — Game Files":"Boom Boom Rocket";
            Font=new Font("Segoe UI",10);BackColor=Color.FromArgb(9,15,23);ForeColor=Color.White;
            ClientSize=new Size(960,manage?LauncherTheme.BaseHeight:ExtrasHeight);FormBorderStyle=FormBorderStyle.FixedSingle;MaximizeBox=false;StartPosition=FormStartPosition.CenterScreen;
            designClient=ClientSize;DoubleBuffered=true;
            Icon=GameIcon();
            AddLabel("01",88,176,60,42,24,LauncherTheme.Cyan);
            AddLabel(dlcOnly?"Boom Boom Rock Pack DLC":manage?"Original game assets":"Your original game package",167,176,727,30,12,Color.White,true);
            AddLabel(dlcOnly?"Choose your legally obtained Rock Pack package to add the extra songs.":"Choose your legally obtained Xbox 360 package. Your original files stay untouched.",167,214,727,24,10,LauncherTheme.Muted);
            AddButton(file,dlcOnly?"Browse DLC package":manage?"Repair / re-import":rerun?"Re-import package":"Browse package",167,250,280);file.Click+=async(s,e)=>await Browse(dlcOnly);
            AddButton(dlc,"Browse DLC (optional)",167,404,280);dlc.Visible=!dlcOnly;dlc.Click+=async(s,e)=>await Browse(true);
            AddButton(skipDlc,"Skip DLC",465,404,140);skipDlc.Visible=false;skipDlc.Click+=(s,e)=>{pendingDlc=null;selectedDlc.Text="";skipDlc.Visible=false;status.Text=game.Ready()?"DLC skipped. Click Play when you're ready.":"DLC skipped. Choose your game package to start.";SetBusy(false);};
            AddLabel("02",88,316,60,42,24,LauncherTheme.Cyan);
            AddLabel(dlcOnly?"Or drag and drop here":"Boom Boom Rock Pack DLC (Optional)",167,316,727,30,12,Color.White,true);
            AddLabel(dlcOnly?"Drop one DLC package or a folder containing it.\nImport completes straight into play. Your saves and settings are kept.":"Import optional DLC before or after your game package, then click Play.\nYou can also add it later from Download Content on the main menu.",167,354,727,36,10,LauncherTheme.Muted);
            selectedDlc.Location=new Point(167,460);selectedDlc.Size=new Size(727,26);selectedDlc.BackColor=Color.Transparent;selectedDlc.ForeColor=LauncherTheme.Cyan;selectedDlc.AutoEllipsis=true;selectedDlc.Text=dlcOnly?"":"You can also drag and drop a package or its folder anywhere in this window.";Controls.Add(selectedDlc);
            choices.Location=new Point(167,460);choices.Size=new Size(727,43);
            choices.BackColor=BackColor;choices.ForeColor=ForeColor;choices.Visible=false;choices.HorizontalScrollbar=true;
            choices.SelectedIndexChanged+=async(s,e)=>{if(!busy&&choices.SelectedItem!=null)await Import(((PackageChoice)choices.SelectedItem).Path,choiceDlc);};Controls.Add(choices);
            if(!manage) {
                AddLabel("03",88,512,60,42,24,LauncherTheme.Cyan);
                AddLabel("Optional extras",167,512,170,30,12,Color.White,true);
                AddLabel("Applied when you click Play.",340,517,300,24,9.5f,LauncherTheme.Muted);
                AddExtra(fullscreen,167,548,727);AddExtra(desktopShortcut,167,588,727);AddExtra(keepSaves,167,628,551);
                keepSaves.CheckedChanged+=(s,e)=>{if(!updatingSaveFolder)KeepSavesChanged();};
                // Centred in the same 38px band as its tick box, right edge in line with the
                // other rows, and clear of the row above so nothing paints over its border.
                AddButton(saveFolder,"Choose folder",734,630,160);saveFolder.Height=34;saveFolder.BringToFront();saveFolder.Click+=(s,e)=>ChooseSaveFolder();
                UpdateSaveFolder();
            }
            status.BackColor=Color.Transparent;status.ForeColor=LauncherTheme.Muted;status.Location=manage?new Point(85,550):new Point(167,676);status.Size=manage?new Size(813,26):new Size(731,24);Controls.Add(status);
            progress.Location=new Point(85,manage?584:706);progress.Size=new Size(813,manage?13:8);progress.Visible=manage;Controls.Add(progress);
            AddButton(cancel,"Close",manage?798:653,manage?609:609+Shift,128);cancel.Click+=(s,e)=>Close();CancelButton=cancel;
            AddButton(play,"Play",798,manage?609:609+Shift,128);play.Visible=!manage;play.Enabled=false;
            play.Click+=async(s,e)=>{
                if(busy||pendingDlc!=null||!game.Ready())return;
                if(pendingUserData!=null) {
                    string chosen=pendingUserData.Length==0?game.DefaultUserData:pendingUserData;bool moved=false;
                    await Run(token=>{game.SetUserData(chosen,Report,token);moved=true;},false);
                    if(!moved||IsDisposed||closeRequested)return;
                    pendingUserData=null;UpdateSaveFolder();
                }
                try{game.ApplyExtras(fullscreen.Checked,desktopShortcut.Checked);game.Launch();Close();}catch(Exception error){MessageBox.Show(this,error.Message,"Could not start game",MessageBoxButtons.OK,MessageBoxIcon.Error);}
            };
            AllowDrop=true;
            DragEnter+=(s,e)=>{e.Effect=!busy&&e.Data.GetDataPresent(DataFormats.FileDrop)?DragDropEffects.Copy:DragDropEffects.None;};
            DragDrop+=async(s,e)=>{var paths=e.Data.GetData(DataFormats.FileDrop) as string[];if(paths==null)return;if(paths.Length!=1){status.Text="Drop one package or folder at a time.";return;}await SelectInput(paths[0],dlcOnly,true);};
            FormClosing+=(s,e)=>{if(busy){e.Cancel=true;closeRequested=true;cancellation.Cancel();status.Text="Cancelling safely...";}};
            Shown+=async(s,e)=>{if(GameOpen){TopMost=true;Activate();TopMost=false;}await Initialize();};
            FormClosed+=(s,e)=>ReturnToGame();ResumeLayout(true);
        }
        // Windows scaling has already grown the window by now. At 150% or more on a
        // 1080p or smaller screen it can end up taller than the screen, and Windows
        // would cut off the bottom rows and buttons. Shrink the whole layout (sizes
        // and fonts together, so it keeps its proportions) until it fits.
        protected override void OnLoad(EventArgs e) {
            base.OnLoad(e);
            layoutScale=CurrentAutoScaleDimensions.Height/96f;
            if(FitTo(Screen.FromPoint(Cursor.Position).WorkingArea))CenterToScreen();
        }
        internal bool FitTo(Rectangle area) {
            // Title bar and borders, worked out directly: Width-ClientSize is wrong once capped.
            Size frame=SizeFromClientSize(Size.Empty);int frameWidth=frame.Width,frameHeight=frame.Height;
            float fit=Math.Min((area.Width-frameWidth-16)/(designClient.Width*layoutScale),(area.Height-frameHeight-16)/(designClient.Height*layoutScale));
            if(fit>=1f)return false;
            ShrinkToFit(fit);return true;
        }
        internal void ShrinkToFit(float factor) {
            var fonts=new List<KeyValuePair<Control,Font>>();
            foreach(Control child in Controls)if(!ReferenceEquals(child.Font,Font))fonts.Add(new KeyValuePair<Control,Font>(child,child.Font));
            SuspendLayout();
            Font=Scaled(Font,factor);
            foreach(var pair in fonts)pair.Key.Font=Scaled(pair.Value,factor);
            Scale(new SizeF(factor,factor));
            layoutScale*=factor;
            ClientSize=new Size((int)Math.Round(designClient.Width*layoutScale),(int)Math.Round(designClient.Height*layoutScale));
            ResumeLayout(true);Invalidate(true);
        }
        static Font Scaled(Font font,float factor){return new Font(font.FontFamily,Math.Max(6f,font.SizeInPoints*factor),font.Style,GraphicsUnit.Point);}
        protected override void OnPaint(PaintEventArgs e){base.OnPaint(e);LauncherTheme.Paint(e.Graphics,ClientSize,dlcOnly?"D L C   I M P O R T":manage?"G A M E   F I L E S":"",!manage);}
        void AddLabel(string text,int x,int y,int width,int height,float size,Color color,bool bold=false){Controls.Add(new Label{Text=text,Location=new Point(x,y),Size=new Size(width,height),BackColor=Color.Transparent,ForeColor=color,Font=new Font("Segoe UI",size,bold?FontStyle.Bold:FontStyle.Regular)});}
        void AddButton(Button button,string text,int x,int y,int width) {button.Text=text;button.Location=new Point(x,y);button.Size=new Size(width,44);button.FlatStyle=FlatStyle.Flat;button.ForeColor=Color.FromArgb(42,219,255);Controls.Add(button);}
        void AddExtra(ExtraToggle toggle,int x,int y,int width){toggle.Location=new Point(x,y);toggle.Size=new Size(width,38);Controls.Add(toggle);}
        void SetBusy(bool value) {busy=value;bool ready=game.Ready();file.Enabled=!value&&(manage||rerun||!ready);choices.Enabled=dlc.Enabled=skipDlc.Enabled=fullscreen.Enabled=desktopShortcut.Enabled=keepSaves.Enabled=saveFolder.Enabled=!value;play.Enabled=!value&&pendingDlc==null&&ready;cancel.Text=value?"Cancel":"Close";if(!manage)progress.Visible=value;}
        void Report(int value,string text) {if(IsDisposed)return;BeginInvoke(new Action(()=>{progress.Value=Math.Max(0,Math.Min(100,value));status.Text=text;}));}
        async Task Run(Action<CancellationToken> operation,bool launch) {
            if(busy)return;cancellation=new CancellationTokenSource();SetBusy(true);
            try {await Task.Run(()=>operation(cancellation.Token));if(closeRequested){SetBusy(false);Close();return;}if(launch){if(manage){game.Launch();SetBusy(false);Close();}else{choices.Visible=false;skipDlc.Visible=pendingDlc!=null;status.Text="Game ready. Add optional DLC, or click Play to start.";}}}
            catch(OperationCanceledException){status.Text="Import cancelled. Installed files are unchanged.";}
            catch(Exception error){status.Text="Import did not complete.";MessageBox.Show(this,error.Message,"Check your game files",MessageBoxButtons.OK,MessageBoxIcon.Information);}
            finally {SetBusy(false);cancellation.Dispose();if(closeRequested)Close();}
        }
        async Task Initialize() {
            // With the game still open its files are in use; Prepare runs after it closes.
            if(IsDisposed||closeRequested)return;
            if(Notice!=null&&!manage){status.Text=Notice;if(game.Ready())return;}
            if(!manage&&game.Ready()){status.Text=rerun?"Game ready. Re-import your package, add DLC or choose Extras, or click Play. Saves and settings are kept.":"Game ready. Add optional DLC, or click Play to start.";return;}
            if(initialInput!=null){await SelectInput(initialInput,dlcOnly,true);return;}
            if(!manage)await Find(game.Root,false,false);
            else status.Text=dlcOnly?"Choose your Boom Boom Rock Pack DLC package. Import starts as soon as you select it.":"Import optional DLC, or repair assets. Saves and settings are preserved.";
        }
        // Same multi-size icon as the game, so the title bar and taskbar match it.
        static Icon GameIcon() {
            try {
                using(var stream=typeof(ImportForm).Assembly.GetManifestResourceStream("Bbr.GameIcon"))
                    if(stream!=null)return new Icon(stream);
            }catch(ArgumentException){}
            try {return Icon.ExtractAssociatedIcon(Application.ExecutablePath);}catch{return null;}
        }
        // Only now that a valid package is chosen: close the game normally (it saves
        // and shuts down as if closed from its window), then import and restart it.
        void CloseRunningGame(CancellationToken token) {
            Report(5,"Closing the game to add the DLC...");
            RunningGame.Refresh();RunningGame.CloseMainWindow();
            for(int waited=0;!RunningGame.WaitForExit(250);waited+=250) {
                token.ThrowIfCancellationRequested();
                if(waited>=30000)throw new IOException("The game is still closing. Try again in a moment.");
            }
        }
        // Closed without importing: put the still-running game back in front.
        void ReturnToGame() {
            if(!GameOpen)return;
            try {RunningGame.Refresh();if(RunningGame.MainWindowHandle!=IntPtr.Zero)SetForegroundWindow(RunningGame.MainWindowHandle);}catch(InvalidOperationException){}
        }
        void UpdateSaveFolder() {
            string shown=pendingUserData==null?game.CustomUserData():pendingUserData.Length==0?null:pendingUserData;
            updatingSaveFolder=true;keepSaves.Checked=shown!=null;updatingSaveFolder=false;
            keepSaves.Detail=shown==null?"Off: they stay in this folder (resources\\userdata).":shown;
            keepSaves.DetailAccent=shown!=null;
        }
        void KeepSavesChanged() {
            if(busy){UpdateSaveFolder();return;}
            if(keepSaves.Checked){ChooseSaveFolder();return;}
            pendingUserData=game.CustomUserData()==null?null:"";UpdateSaveFolder();
            if(pendingUserData!=null)status.Text="Click Play to keep saves in this folder again (resources\\userdata). Your other folder is kept.";
        }
        void ChooseSaveFolder() {
            using(var picker=new FolderBrowserDialog{Description="Choose where to keep your Boom Boom Rocket saves and user data.",ShowNewFolderButton=true}) {
                string current=game.UserData;if(Directory.Exists(current))picker.SelectedPath=current;
                if(picker.ShowDialog(this)!=DialogResult.OK){UpdateSaveFolder();return;}
                try {
                    string target=game.ResolveUserData(picker.SelectedPath);
                    if(string.Equals(target,game.DefaultUserData,StringComparison.OrdinalIgnoreCase)){pendingUserData=game.CustomUserData()==null?null:"";}
                    else pendingUserData=target;
                    UpdateSaveFolder();
                    status.Text=pendingUserData==null?"That is already your save folder.":
                        PortableGame.HasSaveData(target)?"Existing saves found there. Click Play to use them.":
                        "Click Play to copy your saves there. The old folder is kept.";
                }catch(IOException error){UpdateSaveFolder();MessageBox.Show(this,error.Message,"Choose another folder",MessageBoxButtons.OK,MessageBoxIcon.Information);}
            }
        }
        async Task Browse(bool addon) {
            using(var picker=new OpenFileDialog{Title=addon?"Choose Boom Boom Rock Pack DLC":"Choose your original Boom Boom Rocket package",Filter="Xbox 360 package or default.xex (all files)|*.*",CheckFileExists=true,RestoreDirectory=true,InitialDirectory=game.Root})
                if(picker.ShowDialog(this)==DialogResult.OK)await SelectInput(picker.FileName,addon);
        }
        internal async Task SelectInput(string path,bool addon,bool detect=false) {
            if(busy)return;
            // An unpacked copy (default.xex or the folder holding it).
            string unpacked=!addon?PortableGame.UnpackedFolder(path):null;
            if(unpacked!=null){await ImportUnpacked(unpacked);return;}
            if(Directory.Exists(path)) {
                string legacy=!addon&&!game.Ready()?game.LegacyResources(path):null;
                if(legacy!=null){await Run(token=>{game.Adopt(legacy,Report,token);if(pendingDlc!=null){game.Import(pendingDlc,true,Report,token);pendingDlc=null;}},true);return;}
                await Find(path,addon,true);
            }else {
                if(detect&&!addon) {
                    try {PortableGame.ValidatePackage(path,true);addon=true;}catch(InvalidDataException){}catch(IOException){}
                }
                await Import(path,addon);
            }
        }
        async Task Find(string path,bool addon,bool nested) {
            List<string> found=null;
            await Run(token=>{found=PortableGame.FindPackages(path,addon,nested,token);
                if(nested&&!addon&&game.Ready()&&found.Count==0){found=PortableGame.FindPackages(path,true,true,token);if(found.Count>0)addon=true;}
            },false);
            if(IsDisposed||closeRequested||found==null)return;
            if(found.Count==1){await Import(found[0],addon);return;}
            choices.Items.Clear();choiceDlc=addon;choices.Visible=found.Count>1;
            foreach(string candidate in found)choices.Items.Add(new PackageChoice{Path=candidate});
            status.Text=found.Count>1?"Multiple compatible packages found. Click the one to import.":addon?"No compatible Rock Pack DLC found. Browse for a DLC package or drop another folder.":"Choose your original package to start. DLC is optional and can be added later.";
        }
        async Task ImportUnpacked(string folder) {
            if(!manage&&!rerun&&game.Ready()){status.Text="Game package already imported. Add optional DLC, or click Play.";return;}
            await Run(token=>{
                if(GameOpen){InstallEngine.ValidateSupportedXex(Path.Combine(folder,"default.xex"));CloseRunningGame(token);game.Prepare(Report,token);}
                game.ImportFolder(folder,Report,token);
                if(pendingDlc!=null){game.Import(pendingDlc,true,Report,token);pendingDlc=null;}
            },true);
        }
        async Task Import(string path,bool addon) {
            if(!addon&&!manage&&!rerun&&game.Ready()){status.Text="Game package already imported. Add optional DLC, or click Play.";return;}
            if(addon&&!game.Ready()) {
                bool valid=false;
                await Run(token=>{token.ThrowIfCancellationRequested();PortableGame.ValidatePackage(path,true);valid=true;},false);
                if(valid&&!IsDisposed&&!closeRequested){pendingDlc=path;selectedDlc.Text="Selected DLC: "+Path.GetFileName(path);skipDlc.Visible=true;choices.Visible=false;status.Text="DLC selected. Choose your game package to import both, then click Play.";}
                return;
            }
            await Run(token=>{
                if(GameOpen){PortableGame.ValidatePackage(path,addon);CloseRunningGame(token);game.Prepare(Report,token);}
                game.Import(path,addon,Report,token);
                if(!addon&&pendingDlc!=null){game.Import(pendingDlc,true,Report,token);pendingDlc=null;}
            },true);
        }
    }
}
