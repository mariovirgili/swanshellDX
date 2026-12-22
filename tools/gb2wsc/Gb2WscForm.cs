// GB2WSC - the window: the plugin's files, the folder of the games, the
// folder of the .wsc files, the games chosen, the plugin's settings the
// images start with, and a log. From a command line (no window):
//   Gb2Wsc.exe -cli <gbswan.elf> <PLUG_GB.BIN> <out folder> <game or folder> ...
//       [-frames N] [-passes N] [-tiers -1..2] [-noold] [-jobs N] [-regions N] [-fill F] [-hints 0..31]
//       [-bigsize 64|96|128]
//       [-dyn file]... [-lists folder] [-bezel file]
//       [-cfg frameskip,volume,mute,palette,border,refresh[,ips]]
// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;
using GbDyn;

namespace Gb2Wsc
{
    public sealed class MainForm : Form
    {
        readonly TextBox elfBox = new TextBox(), binBox = new TextBox(), srcBox = new TextBox(), dstBox = new TextBox(), bezelBox = new TextBox();
        readonly CheckBox subBox = new CheckBox(), oldBox = new CheckBox(), cfgBox = new CheckBox(), muteBox = new CheckBox(), borderBox = new CheckBox();
        readonly ComboBox scanBox = new ComboBox(), fsBox = new ComboBox(), palBox = new ComboBox(), refBox = new ComboBox(), sizeBox = new ComboBox();
        readonly NumericUpDown framesBox = new NumericUpDown(), passesBox = new NumericUpDown(), volBox = new NumericUpDown(), jobsBox = new NumericUpDown();
        readonly ListView list = new ListView();
        // (every game of the folder, shown or not: the list shows those the filter lets through)
        readonly List<ListViewItem> all = new List<ListViewItem>();
        readonly TextBox filterBox = new TextBox();
        // (the games checked, kept here: an item's own Checked cannot be asked while it is
        // not in the list or is still being put there - .NET throws, patch 483)
        readonly HashSet<ListViewItem> picked = new HashSet<ListViewItem>();
        bool filling;
        readonly Button goBtn = new Button(), stopBtn = new Button();
        readonly ProgressBar bar = new ProgressBar();
        ToolSettings settings;
        readonly TextBox log = new TextBox();
        readonly Label countLbl = new Label();
        volatile bool stop;
        bool running;
        string listed;

        Label L(string t, int x, int y, AnchorStyles a)
        {
            var l = new Label { Text = t, AutoSize = true, Location = new Point(x, y + 4), Anchor = a };
            Controls.Add(l);
            return l;
        }
        Button B(string t, int x, int y, int w, AnchorStyles a, EventHandler h)
        {
            var b = new Button { Text = t, Anchor = a };
            b.SetBounds(x, y - 1, w, 25);
            b.Click += h;
            Controls.Add(b);
            return b;
        }
        void Row(TextBox box, string label, int y, EventHandler browse)
        {
            L(label, 10, y, AnchorStyles.Top | AnchorStyles.Left);
            box.SetBounds(130, y, 590, 23);
            box.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(box);
            B("Browse...", 730, y, 90, AnchorStyles.Top | AnchorStyles.Right, browse);
        }

        public MainForm()
        {
            Text = "GB2WSC " + Gb2WscBuilder.Version + " - Game Boy games as .wsc for the nileswan (gbswan AOT)";
            ClientSize = new Size(830, 690);
            MinimumSize = new Size(700, 600);
            Font = new Font("Segoe UI", 9f);
            const AnchorStyles BL = AnchorStyles.Bottom | AnchorStyles.Left;

            Row(elfBox, "Plugin gbswan.elf:", 10, delegate { PickFile(elfBox, "gbswan.elf, gbcswan.elf|*.elf"); });
            Row(binBox, "Plugin PLUG_GB.BIN:", 40, delegate { PickFile(binBox, "PLUG_GB.BIN, PLUG_GBC.BIN|*.BIN"); });
            Row(srcBox, "Games' folder:", 70, delegate { if (PickDir(srcBox, "The folder of the Game Boy games (.gb)")) Fill(); });
            Row(dstBox, ".wsc folder:", 100, delegate { PickDir(dstBox, "The folder the .wsc files go in"); });
            subBox.Text = "Subfolders too";
            subBox.SetBounds(130, 128, 130, 22);
            subBox.CheckedChanged += delegate { Fill(); };
            Controls.Add(subBox);
            // the filter: the games whose name has every word typed. A game
            // checked stays checked when it is not shown, and when the
            // filter is cleared
            L("Filter:", 280, 128, AnchorStyles.Top | AnchorStyles.Left);
            filterBox.SetBounds(330, 128, 300, 22);
            filterBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            filterBox.TextChanged += delegate { ShowGames(); };
            Controls.Add(filterBox);
            B("Clear", 635, 128, 60, AnchorStyles.Top | AnchorStyles.Right, delegate { filterBox.Text = ""; list.Focus(); });
            B("Reload list", 730, 128, 90, AnchorStyles.Top | AnchorStyles.Right, delegate { listed = null; Fill(); });
            srcBox.Leave += delegate { Fill(); };
            elfBox.Leave += delegate { Guess(); };

            list.SetBounds(10, 156, 810, 230);
            list.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            list.View = View.Details;
            list.CheckBoxes = true;
            list.FullRowSelect = true;
            list.Columns.Add("Game", 520);
            list.Columns.Add("Played .dyn", 80);
            list.Columns.Add("Result", 180);
            list.ItemChecked += (s, ev) =>
            {
                if (filling) return;
                bool on;
                try { on = ev.Item.Checked; }
                catch (ArgumentOutOfRangeException) { return; }
                if (on) picked.Add(ev.Item); else picked.Remove(ev.Item);
                Count();
            };
            list.KeyDown += (s, ev) =>
            {
                if (ev.KeyCode == Keys.Space && list.SelectedItems.Count > 1)
                {
                    bool on = !list.SelectedItems[0].Checked;
                    foreach (ListViewItem it in list.SelectedItems) it.Checked = on;
                    ev.Handled = true;
                    ev.SuppressKeyPress = true;
                }
            };
            Controls.Add(list);

            int y = 394;
            B("Check all", 10, y, 90, BL, delegate { foreach (ListViewItem it in list.Items) it.Checked = true; });
            B("Check none", 105, y, 90, BL, delegate { foreach (ListViewItem it in list.Items) it.Checked = false; });
            countLbl.SetBounds(205, y + 4, 300, 20);
            countLbl.Anchor = BL;
            Controls.Add(countLbl);

            // the blocks
            y = 426;
            L("Code found by:", 10, y, BL);
            L("run, frames", 130, y, BL);
            Num(framesBox, 205, y, 70, 300, 60000, 6000, 500);
            L("passes", 285, y, BL);
            Num(passesBox, 332, y, 45, 1, 8, 3, 1);
            L("static walk", 390, y, BL);
            Combo(scanBox, 460, y, 170, new[] { "none", "the walk", "+ pointers after code", "+ the raw ROM (all)" }, 3);
            oldBox.Text = "Played .dyn beside the game";
            oldBox.Checked = true;
            oldBox.SetBounds(640, y, 185, 22);
            oldBox.Anchor = BL;
            Controls.Add(oldBox);

            // the plugin's settings the image starts with
            y = 458;
            cfgBox.Text = "Settings at the start:";
            cfgBox.SetBounds(10, y, 140, 22);
            cfgBox.Anchor = BL;
            cfgBox.CheckedChanged += delegate { CfgEnable(); };
            Controls.Add(cfgBox);
            L("frameskip", 155, y, BL);
            Combo(fsBox, 215, y, 60, new[] { "OFF", "AUTO", "1", "2", "3", "5" }, 0);
            L("volume", 285, y, BL);
            Num(volBox, 332, y, 45, 0, 8, 8, 1);
            muteBox.Text = "sound off";
            muteBox.SetBounds(390, y, 80, 22);
            muteBox.Anchor = BL;
            Controls.Add(muteBox);
            L("palette", 475, y, BL);
            Combo(palBox, 520, y, 75, new[] { "GREY", "GREEN", "POCKET", "LIGHT", "SOFT" }, 0);
            L("refresh", 605, y, BL);
            // (the last two: SCREEN: IPS, the plugin's frame in two runs for a
            // SwanCrystal with an IPS screen kit - GB-IPS.md)
            Combo(refBox, 650, y, 80, new[] { "60 Hz", "75 Hz", "50 Hz", "60 Hz IPS", "50 Hz IPS" }, 1);
            borderBox.Text = "black border";
            borderBox.SetBounds(736, y, 90, 22);
            borderBox.Anchor = BL;
            Controls.Add(borderBox);
            y = 488;
            L("Bezel (GBBEZEL.BIN):", 10, y, BL);
            bezelBox.SetBounds(130, y, 590, 23);
            bezelBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(bezelBox);
            B("Browse...", 730, y, 90, AnchorStyles.Bottom | AnchorStyles.Right, delegate { PickFile(bezelBox, "GBBEZEL.BIN|*.BIN|All files|*.*"); });

            y = 520;
            goBtn.Text = "Make .wsc";
            goBtn.SetBounds(10, y, 110, 28);
            goBtn.Anchor = BL;
            goBtn.Click += delegate { Go(); };
            stopBtn.Text = "Stop";
            stopBtn.SetBounds(125, y, 70, 28);
            stopBtn.Anchor = BL;
            stopBtn.Enabled = false;
            stopBtn.Click += delegate { stop = true; };
            Controls.Add(goBtn);
            Controls.Add(stopBtn);
            L("at once", 205, y + 2, BL);
            Num(jobsBox, 255, y + 2, 45, 1, 16, Math.Max(1, Environment.ProcessorCount / 2), 1);
            // (patch 496) the image's size: a Color game's image in the
            // layout of the games of 4 MiB, with eight regions - for a
            // game whose seen blocks an image of 4 MiB has no room for
            L("image", 310, y + 2, BL);
            Combo(sizeBox, 350, y + 2, 185, new[] { "auto: 4 MiB, 6 when it needs", "6 MiB: more regions (Color)", "8 MiB: more regions (Color)", "4 MiB (6 for a game of 4)" }, 0);
            bar.SetBounds(545, y + 3, 275, 22);
            bar.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            Controls.Add(bar);

            log.Multiline = true;
            log.ReadOnly = true;
            log.ScrollBars = ScrollBars.Vertical;
            log.SetBounds(10, 556, 810, 124);
            log.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            log.Font = new Font(FontFamily.GenericMonospace, 8.5f);
            Controls.Add(log);
            FormClosing += (s, ev) => { if (running) { stop = true; ev.Cancel = true; } else settings.Save(); };
            // (Gb2Wsc.cfg beside the program: the files, the folders and the choices of the last time)
            settings = new ToolSettings(this);
            settings.Add("elf", elfBox); settings.Add("plugin", binBox); settings.Add("games", srcBox); settings.Add("wsc", dstBox);
            settings.Add("subfolders", subBox); settings.Add("frames", framesBox); settings.Add("passes", passesBox);
            settings.Add("scan", scanBox); settings.Add("played", oldBox); settings.Add("jobs", jobsBox); settings.Add("image", sizeBox);
            settings.Add("settings", cfgBox); settings.Add("frameskip", fsBox); settings.Add("volume", volBox); settings.Add("mute", muteBox);
            settings.Add("palette", palBox); settings.Add("refresh", refBox); settings.Add("border", borderBox); settings.Add("bezel", bezelBox);
            settings.Load();
            CfgEnable();
            Fill();
            Shown += delegate
            {
                try { Log("GB2WSC " + Gb2WscBuilder.Version + ", Unicorn " + Gb2WscBuilder.UnicornVersion()); }
                catch (Exception) { Log("unicorn.dll not found beside the program: put the 64-bit Unicorn 2 library there."); }
            };
        }

        void Num(NumericUpDown n, int x, int y, int w, int min, int max, int val, int step)
        {
            n.SetBounds(x, y, w, 23);
            n.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            n.Minimum = min; n.Maximum = max; n.Increment = step; n.Value = Math.Min(max, Math.Max(min, val));
            Controls.Add(n);
        }
        void Combo(ComboBox c, int x, int y, int w, string[] items, int sel)
        {
            c.SetBounds(x, y, w, 23);
            c.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            c.DropDownStyle = ComboBoxStyle.DropDownList;
            c.Items.AddRange(items);
            c.SelectedIndex = sel;
            Controls.Add(c);
        }
        void CfgEnable()
        {
            foreach (Control c in new Control[] { fsBox, volBox, muteBox, palBox, refBox, borderBox }) c.Enabled = cfgBox.Checked && !running;
        }

        void PickFile(TextBox box, string filter)
        {
            using (var d = new OpenFileDialog())
            {
                d.Filter = filter;
                try { if (box.Text.Length > 0) d.InitialDirectory = Path.GetDirectoryName(box.Text); } catch (Exception) { }
                if (d.ShowDialog(this) != DialogResult.OK) return;
                box.Text = d.FileName;
                if (box == elfBox) Guess(true);
            }
        }
        // PLUG_GB.BIN from the .elf's place: the repository's build/ and dist/NILESWAN/, or beside it
        // (picked: an .elf chosen now - its plugin put in whatever was there,
        // gbcswan.elf's PLUG_GBC.BIN in place of PLUG_GB.BIN and back)
        void Guess(bool picked = false)
        {
            if ((binBox.Text.Length > 0 && !picked) || elfBox.Text.Length == 0) return;
            try
            {
                string dir = Path.GetDirectoryName(Path.GetFullPath(elfBox.Text));
                // (gbcswan.elf goes with PLUG_GBC.BIN)
                string bin = Path.GetFileName(elfBox.Text).ToLowerInvariant().StartsWith("gbc") ? "PLUG_GBC.BIN" : "PLUG_GB.BIN";
                foreach (string p in new[] { Path.Combine(dir, bin), Path.Combine(Path.Combine(Path.Combine(Path.GetDirectoryName(dir) ?? dir, "dist"), "NILESWAN"), bin) })
                    if (File.Exists(p)) { binBox.Text = p; return; }
            }
            catch (Exception) { }
        }
        bool PickDir(TextBox box, string what)
        {
            using (var d = new FolderBrowserDialog())
            {
                d.SelectedPath = Directory.Exists(box.Text) ? box.Text : "";
                d.Description = what;
                if (d.ShowDialog(this) != DialogResult.OK) return false;
                box.Text = d.SelectedPath;
                return true;
            }
        }

        void Fill()
        {
            string src = srcBox.Text.Trim();
            string key = src + "|" + subBox.Checked;
            if (running || key == listed) return;
            listed = key;
            all.Clear();
            picked.Clear();
            if (Directory.Exists(src))
            {
                var files = new List<string>();
                try
                {
                    // (.gbc too: gbcswan's images, with its .elf and PLUG_GBC.BIN)
                    foreach (string p in Directory.GetFiles(src, "*.gb*", subBox.Checked ? SearchOption.AllDirectories : SearchOption.TopDirectoryOnly))
                    {
                        string x = Path.GetExtension(p).ToLowerInvariant();
                        if (x == ".gb" || x == ".gbc") files.Add(p);
                    }
                }
                catch (Exception e) { Log("The list: " + e.Message); }
                files.Sort(StringComparer.OrdinalIgnoreCase);
                foreach (string p in files)
                {
                    var it = new ListViewItem(Rel(src, p));
                    it.SubItems.Add(File.Exists(Path.ChangeExtension(p, ".dyn")) ? "yes" : "");
                    it.SubItems.Add("");
                    it.Tag = p;
                    all.Add(it);
                }
            }
            ShowGames();
        }
        // The games the filter lets through into the list (all of them
        // with no filter), each as it was: checked or not, selected or not.
        void ShowGames()
        {
            string[] words = filterBox.Text.ToLowerInvariant().Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries);
            var shown = new List<ListViewItem>();
            foreach (ListViewItem it in all)
            {
                string n = it.Text.ToLowerInvariant();
                bool ok = true;
                foreach (string w in words) if (n.IndexOf(w, StringComparison.Ordinal) < 0) { ok = false; break; }
                if (ok) shown.Add(it);
            }
            // (the item to keep in view: the one with the focus, or the first selected)
            ListViewItem keep = list.FocusedItem != null && list.FocusedItem.Selected ? list.FocusedItem : list.SelectedItems.Count > 0 ? list.SelectedItems[0] : null;
            filling = true;
            list.BeginUpdate();
            list.Items.Clear();
            list.Items.AddRange(shown.ToArray());
            foreach (ListViewItem it in shown)
            {
                try { it.Checked = picked.Contains(it); }
                catch (ArgumentOutOfRangeException) { }
            }
            list.EndUpdate();
            filling = false;
            if (keep != null && keep.ListView == list) { keep.Selected = true; keep.Focused = true; keep.EnsureVisible(); }
            Count();
        }
        static string Rel(string root, string p)
        {
            string r = Path.GetFullPath(root).TrimEnd(Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar) + Path.DirectorySeparatorChar;
            string f = Path.GetFullPath(p);
            return f.StartsWith(r, StringComparison.OrdinalIgnoreCase) ? f.Substring(r.Length) : Path.GetFileName(p);
        }
        void Count()
        {
            int c = picked.Count;
            countLbl.Text = list.Items.Count == all.Count ? string.Format("{0} of {1} games checked", c, all.Count)
                : string.Format("{0} of {1} games checked, {2} shown", c, all.Count, list.Items.Count);
        }
        void Log(string s)
        {
            if (InvokeRequired) { BeginInvoke(new Action<string>(Log), s); return; }
            log.AppendText(s + Environment.NewLine);
        }

        void Go()
        {
            settings.Save();
            string src = srcBox.Text.Trim(), dst = dstBox.Text.Trim();
            if (!File.Exists(elfBox.Text) || !File.Exists(binBox.Text)) { MessageBox.Show(this, "Choose the plugin's gbswan.elf and PLUG_GB.BIN (of one build).", Text); return; }
            if (!Directory.Exists(src)) { MessageBox.Show(this, "Choose the games' folder.", Text); return; }
            if (dst.Length == 0) { MessageBox.Show(this, "Choose the folder for the .wsc files.", Text); return; }
            var jobs = new List<ListViewItem>();
            var outs = new List<string>();
            var taken = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (ListViewItem it in all)
            {
                if (!picked.Contains(it)) continue;
                string outp;
                try { outp = Path.GetFullPath(Path.Combine(dst, Path.GetFileNameWithoutExtension((string) it.Tag) + ".wsc")); }
                catch (Exception e) { Log(it.Text + ": " + e.Message); continue; }
                if (!taken.Add(outp)) { Log(it.Text + ": left out, another game's .wsc has its name"); it.SubItems[2].Text = "same name"; continue; }
                jobs.Add(it);
                outs.Add(outp);
                it.SubItems[2].Text = "...";
            }
            if (jobs.Count == 0) { MessageBox.Show(this, "Check at least one game.", Text); return; }
            var o = new BuildOptions
            {
                Elf = elfBox.Text, Plugin = binBox.Text,
                Frames = (int) framesBox.Value, Passes = (int) passesBox.Value,
                UseOld = oldBox.Checked, Tiers = scanBox.SelectedIndex - 1,
                BigSize = sizeBox.SelectedIndex == 1 ? 96 : sizeBox.SelectedIndex == 2 ? 128 : sizeBox.SelectedIndex == 3 ? 64 : 0,
                Bezel = bezelBox.Text.Trim().Length > 0 ? bezelBox.Text.Trim() : null,
                Cfg = cfgBox.Checked ? Cfg.Make(fsBox.SelectedIndex, (int) volBox.Value, muteBox.Checked, palBox.SelectedIndex, borderBox.Checked, refBox.SelectedIndex == 3 ? 0 : refBox.SelectedIndex == 4 ? 2 : refBox.SelectedIndex, refBox.SelectedIndex >= 3) : null
            };
            int par = (int) jobsBox.Value;
            running = true;
            stop = false;
            SetBusy(true);
            bar.Maximum = jobs.Count;
            bar.Value = 0;
            Log(string.Format("{0} games to {1}", jobs.Count, dst));
            int done = 0, ok = 0;
            var t = new Thread(() =>
            {
                var po = new ParallelOptions { MaxDegreeOfParallelism = par };
                Parallel.For(0, jobs.Count, po, (i, state) =>
                {
                    if (stop) { state.Stop(); return; }
                    var item = jobs[i];
                    BeginInvoke(new Action(() => { item.SubItems[2].Text = "working"; }));
                    BuildResult r = Gb2WscBuilder.Build((string) item.Tag, outs[i], o, () => stop, Log);
                    Interlocked.Increment(ref done);
                    if (r.Error == null) Interlocked.Increment(ref ok);
                    Log(r.ToString());
                    BeginInvoke(new Action(() =>
                    {
                        item.SubItems[2].Text = r.Error == null ? string.Format("{0} KiB, {1} blocks", r.SizeKb, r.Done) : "failed";
                        bar.Value = Math.Min(bar.Maximum, done);
                    }));
                });
                BeginInvoke(new Action(() =>
                {
                    Log(string.Format("Done: {0} .wsc written, {1} not{2}.", ok, done - ok, stop ? " (stopped)" : ""));
                    foreach (var it in jobs) if (it.SubItems[2].Text == "..." || it.SubItems[2].Text == "working") it.SubItems[2].Text = "";
                    running = false;
                    SetBusy(false);
                }));
            });
            t.IsBackground = true;
            t.Start();
        }

        void SetBusy(bool on)
        {
            foreach (Control c in Controls)
                if (c != stopBtn && c != log && c != bar && !(c is Label)) c.Enabled = !on;
            stopBtn.Enabled = on;
            if (!on) CfgEnable();
        }
    }

    static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            if (args.Length > 0 && args[0] == "-cli") return Cli(args);
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
            return 0;
        }

        static int Cli(string[] args)
        {
            var o = new BuildOptions();
            string outDir = null;
            int jobs = 1;       // (-jobs N: that many games at a time, as the window's "jobs")
            var inputs = new List<string>();
            for (int i = 1; i < args.Length; i++)
            {
                string s = args[i];
                if (s == "-frames") o.Frames = int.Parse(args[++i]);
                else if (s == "-passes") o.Passes = int.Parse(args[++i]);
                else if (s == "-tiers") o.Tiers = int.Parse(args[++i]);
                else if (s == "-regions") o.Regions = int.Parse(args[++i]);
                else if (s == "-hints") o.Hints = int.Parse(args[++i]);
                else if (s == "-bigsize") o.BigSize = int.Parse(args[++i]);
                else if (s == "-fill") o.Fill = double.Parse(args[++i], CultureInfo.InvariantCulture);
                else if (s == "-noold") o.UseOld = false;
                else if (s == "-jobs") jobs = Math.Max(1, int.Parse(args[++i]));
                else if (s == "-lists") o.ListsDir = args[++i];
                else if (s == "-bezel") o.Bezel = args[++i];
                else if (s == "-dyn") { if (o.DynFiles == null) o.DynFiles = new List<string>(); o.DynFiles.Add(args[++i]); }
                else if (s == "-cfg")
                {
                    string[] v = args[++i].Split(new char[] { ',' });
                    o.Cfg = Cfg.Make(int.Parse(v[0]), int.Parse(v[1]), v[2] != "0", int.Parse(v[3]), v[4] != "0", int.Parse(v[5]), v.Length > 6 && v[6] != "0");
                }
                else if (o.Elf == null) o.Elf = s;
                else if (o.Plugin == null) o.Plugin = s;
                else if (outDir == null) outDir = s;
                else inputs.Add(s);
            }
            if (outDir == null || inputs.Count == 0)
            {
                Console.Error.WriteLine("Gb2Wsc.exe -cli <gbswan.elf> <PLUG_GB.BIN> <out folder> <game or folder> ... [-frames N] [-passes N] [-tiers -1..2] [-noold] [-jobs N] [-regions N] [-fill F] [-hints 0..31] [-bigsize 64|96|128] [-dyn file]... [-lists folder] [-bezel file] [-cfg frameskip,volume,mute,palette,border,refresh[,ips]]");
                return 2;
            }
            var roms = new List<string>();
            foreach (string p in inputs)
            {
                if (Directory.Exists(p)) { foreach (string f in Directory.GetFiles(p, "*.gb")) roms.Add(f); foreach (string f in Directory.GetFiles(p, "*.gbc")) roms.Add(f); }
                else roms.Add(p);
            }
            int bad = 0;
            object gate = new object();
            Parallel.For(0, roms.Count, new ParallelOptions { MaxDegreeOfParallelism = jobs }, i =>
            {
                string rom = roms[i];
                var r = Gb2WscBuilder.Build(rom, Path.Combine(outDir, Path.GetFileNameWithoutExtension(rom) + ".wsc"), o, null, t => { lock (gate) Console.WriteLine(t); });
                if (r.Error != null) Interlocked.Increment(ref bad);
                lock (gate) Console.WriteLine(r);
            });
            return bad == 0 ? 0 : 1;
        }
    }
}
