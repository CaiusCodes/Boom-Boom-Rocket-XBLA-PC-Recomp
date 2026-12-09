using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using Bbr.Setup;

namespace Bbr.Launcher {
    // "Boom Boom Rocket.exe --prepare --game <path>": the setup window's check
    // and import with no window, for RecompLauncher's Easy Setup and scripts.
    // <path> is the base package, a folder holding it (plus any Rock Pack DLC
    // package), or an unpacked copy (default.xex or its folder).
    // stdout gets "progress <0.00-1.00> <text>" lines; exit 0 when the game is
    // ready to play, otherwise exit 1 with one line on stderr. Nothing is
    // started and no window or message box is shown. A wrong copy also prints
    // "wrong-input game <reason>" on stdout for RecompLauncher.
    internal static class Prepare {
        [DllImport("kernel32.dll")] static extern IntPtr GetStdHandle(int handle);
        [DllImport("kernel32.dll")] static extern bool AttachConsole(int process);

        internal static int Run(string[] args) {
            // A windowed EXE has no console. Launchers redirect stdout, which
            // works as is; from a command prompt, write to that console instead.
            if(GetStdHandle(-11)==IntPtr.Zero)AttachConsole(-1);
            string last=null;
            Action<double,string> progress=(fraction,text)=>{
                text=OneLine(text);
                string line="progress "+Math.Max(0,Math.Min(1,fraction)).ToString("0.00",CultureInfo.InvariantCulture)+" "+(text.Length==0?"Working":text);
                if(line==last)return;
                last=line;Console.Out.WriteLine(line);Console.Out.Flush();
            };
            try {
                string input=null;
                for(int i=0;i<args.Length;i++) {
                    string arg=args[i];
                    if(arg=="--prepare")continue;
                    if(arg=="--game")input=i+1<args.Length?args[++i]:null;
                    else if(arg.StartsWith("--game="))input=arg.Substring(7);
                    else if(input==null&&!arg.StartsWith("--"))input=arg;
                    else throw new ArgumentException("Unknown option for --prepare: "+arg);
                }
                if(string.IsNullOrWhiteSpace(input))throw new ArgumentException("--prepare needs the game: --game <path to default.xex, its folder, or the game package>");
                if(!File.Exists(input)&&!Directory.Exists(input))throw new FileNotFoundException("Game not found: "+input);
                progress(0,"Starting");
                var game=new PortableGame(AppDomain.CurrentDomain.BaseDirectory);
                var cancel=CancellationToken.None;
                game.Recover();

                string unpacked=PortableGame.UnpackedFolder(input),package=null;var dlc=new List<string>();
                if(unpacked==null&&File.Exists(input))package=input;
                else if(unpacked==null) {
                    progress(0,"Looking for your game package");
                    var found=PortableGame.FindPackages(input,false,true,cancel);
                    if(found.Count==0)throw new InvalidDataException("No supported Boom Boom Rocket package or default.xex was found in "+input+".");
                    if(found.Count>1)throw new InvalidDataException("Several game packages were found in "+input+". Choose one package file.");
                    package=found[0];
                    try {dlc=PortableGame.FindPackages(input,true,true,cancel);}catch(IOException){} // DLC is optional.
                }
                // The base import fills most of the bar; each DLC package the rest.
                double share=dlc.Count==0?1.0:0.8;
                Action<int,string> report=(percent,text)=>progress(percent/100.0*share,text);
                if(unpacked!=null)game.ImportFolder(unpacked,report,cancel);
                else {
                    try {PortableGame.ValidatePackage(package,false);}
                    catch(InvalidDataException) {
                        bool isDlc=false;try{PortableGame.ValidatePackage(package,true);isDlc=true;}catch(InvalidDataException){}catch(IOException){}
                        if(isDlc)throw new InvalidDataException("That is the Rock Pack DLC. Choose the base game package or default.xex.");
                        throw;
                    }
                    game.Import(package,false,report,cancel);
                }
                for(int i=0;i<dlc.Count;i++) {
                    double start=share+(1-share)*i/dlc.Count,size=(1-share)/dlc.Count;
                    game.Import(dlc[i],true,(percent,text)=>progress(start+percent/100.0*size,text),cancel);
                }
                if(!game.Ready())throw new IOException("The install did not finish.");
                progress(1,"Game files ready");
                return 0;
            } catch(Exception error) {
                string message=OneLine(error.Message);
                // A copy that is wrong (not this game, damaged, an unsupported
                // revision or missing files): RecompLauncher's Easy Setup reopens
                // the game row with this reason.
                if(message.Length>0&&(error is InvalidDataException||error is FileNotFoundException||error is EndOfStreamException)) {
                    Console.Out.WriteLine("wrong-input game "+message);Console.Out.Flush();
                }
                Console.Error.WriteLine(message.Length==0?"The install did not finish.":message);Console.Error.Flush();
                return 1;
            }
        }
        static string OneLine(string text) {
            return (text??"").Replace("\r\n"," ").Replace('\r',' ').Replace('\n',' ').Trim();
        }
    }
}
