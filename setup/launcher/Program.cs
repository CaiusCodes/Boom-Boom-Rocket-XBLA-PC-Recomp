using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Windows.Forms;
using Bbr.Setup;

[assembly: AssemblyTitle("Boom Boom Rocket")]
[assembly: AssemblyDescription("Portable Boom Boom Rocket launcher and game-file importer")]
[assembly: AssemblyCompany("CaiusCodes")]
[assembly: AssemblyProduct("Boom Boom Rocket XBLA PC Recomp")]
[assembly: AssemblyVersion("0.9.3.0")]
[assembly: AssemblyFileVersion("0.9.3.0")]
[assembly: System.Runtime.Versioning.TargetFramework(".NETFramework,Version=v4.8")]

namespace Bbr.Launcher {
    internal static class Program {
        [STAThread] static int Main(string[] args) {
            AppContext.SetSwitch("Switch.System.IO.UseLegacyPathHandling",false);
            AppContext.SetSwitch("Switch.System.IO.BlockLongPaths",false);
            if(Array.IndexOf(args,"--prepare")>=0)return Prepare.Run(args);
            try {
                var game=new PortableGame(AppDomain.CurrentDomain.BaseDirectory);
                bool manage=false,dlcOnly=false,setup=false,updates=false;string input=null;Process runningGame=null;
                for(int i=0;i<args.Length;i++) {
                    string arg=args[i];
                    if(arg=="--prepare")continue; // Handled above.
                    else if(arg=="--game"||arg.StartsWith("--game=")) {
                        // RecompLauncher / shortcuts: the player's copy (a package,
                        // a folder, or an unpacked default.xex or its folder).
                        string value=arg=="--game"?(i+1<args.Length?args[++i]:null):arg.Substring(7);
                        if(string.IsNullOrWhiteSpace(value)||!(File.Exists(value)||Directory.Exists(value)))throw new ArgumentException("--game needs the path to your game package, its folder, default.xex or its folder.");
                        input=value;
                    }
                    else if(arg=="--fullscreen")game.RuntimeArguments="--fullscreen=true";
                    else if(arg=="--windowed")game.RuntimeArguments="--fullscreen=false";
                    else if(arg=="--manage")manage=true;
                    else if(arg=="--dlc"){manage=true;dlcOnly=true;}
                    else if(arg=="--updates")updates=true; // Settings > Check for Updates.
                    else if(arg=="--setup")setup=true; // Settings > Run Setup: first-launch window again.
                    else if(arg.StartsWith("--wait-pid=")) {
                        int pid;if(!int.TryParse(arg.Substring(11),out pid))throw new ArgumentException("Invalid game process.");
                        try {using(var process=Process.GetProcessById(pid)) {
                            if(!string.Equals(process.MainModule.FileName,Path.Combine(game.Resources,"boom_boom_rocket.exe"),StringComparison.OrdinalIgnoreCase))throw new IOException("Not this installation's game process.");
                            if(!process.WaitForExit(30000))throw new IOException("The game is still closing. Open Manage Game Files again after it closes.");
                        }}catch(ArgumentException){} // Game already exited before launcher started.
                    }else if(arg.StartsWith("--game-pid=")) {
                        // Download Content: the game stays open behind the DLC window and is
                        // only closed once a package is chosen, so Close returns to the game.
                        int pid;if(!int.TryParse(arg.Substring(11),out pid))throw new ArgumentException("Invalid game process.");
                        try {
                            runningGame=Process.GetProcessById(pid);
                            if(!string.Equals(runningGame.MainModule.FileName,Path.Combine(game.Resources,"boom_boom_rocket.exe"),StringComparison.OrdinalIgnoreCase)){runningGame.Dispose();throw new IOException("Not this installation's game process.");}
                        }catch(ArgumentException){runningGame=null;} // Game already exited.
                    }else if(input==null&&(File.Exists(arg)||Directory.Exists(arg)))input=arg;
                    else throw new ArgumentException("Use Boom Boom Rocket.exe [--game] [package-or-folder], --fullscreen, --windowed, --setup, --manage or --prepare --game <path>.");
                }
                if(updates) {
                    // One update window at a time, however often the row is pressed.
                    bool first;
                    using(var single=new System.Threading.Mutex(true,"BoomBoomRocket.CheckForUpdates",out first)) {
                        if(!first)return 0;
                        Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
                        Application.Run(new UpdateForm(UpdateForm.CurrentVersion(game.Resources)){RunningGame=runningGame});return 0;
                    }
                }
                // A custom save folder on a disconnected drive opens setup instead,
                // so the player can reconnect it or pick another folder.
                string notice=null;
                if(!manage&&!setup&&input==null&&game.Ready()) {
                    if(game.UserDataAvailable()) {
                        game.Prepare((p,s)=>{},System.Threading.CancellationToken.None);
                        game.Launch();return 0;
                    }
                    setup=true;notice="Your save folder is not available: "+game.CustomUserData()+". Reconnect its drive, or change Save folder, then click Play.";
                }
                Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
                Application.Run(new ImportForm(game,manage,input,dlcOnly,setup&&!manage){Notice=notice,RunningGame=runningGame});return 0;
            } catch(Exception error) {
                MessageBox.Show(error.Message,"Boom Boom Rocket",MessageBoxButtons.OK,MessageBoxIcon.Error);
                return 1;
            }
        }
    }
}
