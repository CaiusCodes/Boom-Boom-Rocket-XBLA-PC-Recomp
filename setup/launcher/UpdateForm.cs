using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Net;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace Bbr.Setup {
    // Settings > Check for Updates. Asks GitHub for the latest published release
    // and compares it with this build. Nothing is downloaded or installed: a newer
    // version only offers to open its release page. The game keeps running behind
    // this window, and closing it puts the game back in front.
    internal sealed class UpdateForm : Form {
        internal const string Repository="CaiusCodes/Boom-Boom-Rocket-XBLA-PC-Recomp";
        const string LatestApi="https://api.github.com/repos/"+Repository+"/releases/latest";
        internal const string ReleasesPage="https://github.com/"+Repository+"/releases";
        readonly string current;
        readonly Label heading=new Label(),detail=new Label();
        readonly Button open=new LauncherButton(LauncherTheme.Pink,true),close=new LauncherButton(LauncherTheme.Muted,false);
        string releasePage;bool pageOpened;
        internal Process RunningGame;
        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);

        internal UpdateForm(string currentVersion) {
            current=currentVersion;
            SuspendLayout();AutoScaleDimensions=new SizeF(96,96);AutoScaleMode=AutoScaleMode.Dpi;
            Text="Boom Boom Rocket — Check for Updates";Font=new Font("Segoe UI",10);
            BackColor=Color.FromArgb(9,15,23);ForeColor=Color.White;
            ClientSize=new Size(560,250);FormBorderStyle=FormBorderStyle.FixedSingle;MaximizeBox=false;MinimizeBox=false;
            StartPosition=FormStartPosition.CenterScreen;DoubleBuffered=true;
            try{Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);}catch{}
            heading.Location=new Point(40,40);heading.Size=new Size(480,34);heading.Font=new Font("Segoe UI",15,FontStyle.Bold);
            heading.ForeColor=LauncherTheme.Cyan;heading.BackColor=Color.Transparent;heading.Text="Checking for updates...";
            detail.Location=new Point(40,82);detail.Size=new Size(480,72);detail.ForeColor=LauncherTheme.Muted;detail.BackColor=Color.Transparent;
            detail.Text="You're on version "+current+".";
            Controls.Add(heading);Controls.Add(detail);
            open.Text="Open download page";open.Location=new Point(162,176);open.Size=new Size(210,44);open.Visible=false;
            open.Click+=(s,e)=>{pageOpened=true;OpenPage(releasePage??ReleasesPage);Close();};
            close.Text="Close";close.Location=new Point(392,176);close.Size=new Size(128,44);close.Click+=(s,e)=>Close();
            Controls.Add(open);Controls.Add(close);CancelButton=close;AcceptButton=close;
            Shown+=async(s,e)=>{TopMost=true;Activate();TopMost=false;await Check();};
            FormClosed+=(s,e)=>ReturnToGame();
            ResumeLayout(true);
        }
        protected override void OnPaint(PaintEventArgs e) {
            base.OnPaint(e);
            float scale=ClientSize.Width/560f;
            using(var pen=new Pen(Color.FromArgb(165,LauncherTheme.Cyan)))e.Graphics.DrawLine(pen,24*scale,40*scale,24*scale,150*scale);
        }

        async Task Check() {
            Release latest=null;string failure=null;
            try{latest=await Task.Run(()=>FetchLatest());}
            catch(WebException error){var response=error.Response as HttpWebResponse;failure=response!=null&&response.StatusCode==HttpStatusCode.NotFound?"No published release was found yet.":"Couldn't reach GitHub. Check your internet connection and try again.";}
            catch(Exception){failure="GitHub sent an answer this version doesn't understand.";}
            if(IsDisposed)return;
            if(latest==null) {
                heading.Text="Couldn't check for updates";heading.ForeColor=LauncherTheme.Muted;
                detail.Text=failure+"\nYou're on version "+current+". Releases are listed at github.com/"+Repository+".";
                open.Text="Open releases page";open.Visible=true;releasePage=ReleasesPage;return;
            }
            int compare=CompareVersions(latest.Version,current);
            if(compare>0) {
                heading.Text="Version "+latest.Version+" is available";heading.ForeColor=LauncherTheme.Pink;
                detail.Text="You're on version "+current+". Download the new version from its release page; your saves and settings stay with your current copy.";
                releasePage=latest.Page;open.Visible=true;AcceptButton=open;open.Focus();
            }else {
                heading.Text="You're up to date";
                detail.Text="Version "+current+" is the latest release.";
            }
        }

        internal sealed class Release {internal string Version,Page;}
        static Release FetchLatest() {
            ServicePointManager.SecurityProtocol|=SecurityProtocolType.Tls12;
            var request=(HttpWebRequest)WebRequest.Create(LatestApi);
            request.UserAgent="BoomBoomRocket-Launcher";request.Accept="application/vnd.github+json";
            request.Timeout=request.ReadWriteTimeout=10000;
            using(var response=request.GetResponse())using(var reader=new StreamReader(response.GetResponseStream()))
                return ParseRelease(reader.ReadToEnd());
        }
        internal static Release ParseRelease(string json) {
            var data=new JavaScriptSerializer().Deserialize<Dictionary<string,object>>(json);
            string tag=data["tag_name"] as string,page=data.ContainsKey("html_url")?data["html_url"] as string:null;
            if(string.IsNullOrWhiteSpace(tag)||ParseVersion(tag)==null)throw new InvalidDataException("Unexpected release tag.");
            // Only ever open this project's own GitHub pages.
            if(page==null||!page.StartsWith("https://github.com/"+Repository+"/",StringComparison.OrdinalIgnoreCase))page=ReleasesPage;
            return new Release{Version=tag.Trim().TrimStart('v','V'),Page=page};
        }
        // "v1.2.3" or "0.9" -> numeric parts; anything after them (such as "-beta") is ignored,
        // except a single letter revision such as "0.9a" (see RevisionLetter).
        internal static int[] ParseVersion(string text) {
            if(text==null)return null;
            text=text.Trim().TrimStart('v','V');
            var parts=new List<int>();
            foreach(string piece in text.Split('.')) {
                int length=0;while(length<piece.Length&&char.IsDigit(piece[length]))length++;
                int value;if(length==0||!int.TryParse(piece.Substring(0,length),out value))break;
                parts.Add(value);if(length<piece.Length)break;
            }
            return parts.Count==0?null:parts.ToArray();
        }
        internal static int CompareVersions(string a,string b) {
            int[] x=ParseVersion(a)??new int[0],y=ParseVersion(b)??new int[0];
            for(int i=0;i<Math.Max(x.Length,y.Length);i++) {
                int left=i<x.Length?x[i]:0,right=i<y.Length?y[i]:0;
                if(left!=right)return left.CompareTo(right);
            }
            // Same numbers: "0.9" < "0.9a" < "0.9b".
            return RevisionLetter(a).CompareTo(RevisionLetter(b));
        }
        // The letter that directly follows the last number ("0.9a" -> 'a'), or '\0'.
        internal static char RevisionLetter(string text) {
            if(text==null)return '\0';
            text=text.Trim().TrimStart('v','V');
            int i=0;
            while(i<text.Length&&(char.IsDigit(text[i])||text[i]=='.'))i++;
            if(i==0||!char.IsDigit(text[i-1])||i+1!=text.Length||!char.IsLetter(text[i]))return '\0';
            return char.ToLowerInvariant(text[i]);
        }
        // This build's version, from the release manifest Build-Launcher writes.
        internal static string CurrentVersion(string resources) {
            try {
                var data=new JavaScriptSerializer().Deserialize<Dictionary<string,object>>(File.ReadAllText(Path.Combine(resources,"release-manifest.json")));
                string version=data["version"] as string;
                if(ParseVersion(version)!=null)return version;
            }catch(Exception){}
            var assembly=typeof(UpdateForm).Assembly.GetName().Version;
            return assembly.Major+"."+assembly.Minor;
        }
        static void OpenPage(string page) {
            try{Process.Start(new ProcessStartInfo(page){UseShellExecute=true});}
            catch(Exception){MessageBox.Show("Open "+page+" in your browser.","Check for Updates",MessageBoxButtons.OK,MessageBoxIcon.Information);}
        }
        void ReturnToGame() {
            try {
                // After Open download page the browser should stay in front instead.
                if(pageOpened||RunningGame==null||RunningGame.HasExited)return;
                RunningGame.Refresh();if(RunningGame.MainWindowHandle!=IntPtr.Zero)SetForegroundWindow(RunningGame.MainWindowHandle);
            }catch(InvalidOperationException){}
        }
    }
}
