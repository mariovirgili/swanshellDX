// GbDyn - the window: the folder of the games, the folder of the .dyn
// files, the games chosen (one, some, or the whole folder), and a log.
// Also from a command line (no window):
//   GbDyn.exe -cli <out folder> <game or folder> ... [-frames N] [-passes N] [-max N] [-static] [-noold] [-r]
// SPDX-License-Identifier: GPL-3.0-or-later
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace GbDyn
{
    public sealed class MainForm : Form
    {
        readonly TextBox srcBox = new TextBox(), dstBox = new TextBox();
        readonly Button srcBtn = new Button(), dstBtn = new Button(), listBtn = new Button();
        readonly CheckBox subBox = new CheckBox(), mirrorBox = new CheckBox(), oldBox = new CheckBox(), staticBox = new CheckBox();
        readonly NumericUpDown framesBox = new NumericUpDown(), passesBox = new NumericUpDown(), maxBox = new NumericUpDown();
        readonly ListView list = new ListView();
        readonly Button allBtn = new Button(), noneBtn = new Button(), goBtn = new Button(), stopBtn = new Button();
        readonly ProgressBar bar = new ProgressBar();
        readonly TextBox log = new TextBox();
        readonly Label countLbl = new Label();
        volatile bool stop;
        bool running;
        readonly ToolSettings settings;

        public MainForm()
        {
            Text = "GbDyn " + DynCompiler.Version + " - .dyn files for gbswan and gbcswan";
            ClientSize = new Size(760, 600);
            MinimumSize = new Size(560, 460);
            Font = new Font("Segoe UI", 9f);

            var lbl1 = new Label { Text = "Games' folder:", AutoSize = true, Location = new Point(10, 14) };
            srcBox.SetBounds(120, 10, 520, 23);
            srcBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            srcBtn.Text = "Browse...";
            srcBtn.SetBounds(650, 9, 100, 25);
            srcBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            srcBtn.Click += delegate { Pick(srcBox, true); };

            var lbl2 = new Label { Text = ".dyn folder:", AutoSize = true, Location = new Point(10, 46) };
            dstBox.SetBounds(120, 42, 520, 23);
            dstBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;
            dstBtn.Text = "Browse...";
            dstBtn.SetBounds(650, 41, 100, 25);
            dstBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            dstBtn.Click += delegate { Pick(dstBox, false); };

            subBox.Text = "Subfolders too";
            subBox.SetBounds(120, 72, 130, 22);
            subBox.CheckedChanged += delegate { Fill(); };
            mirrorBox.Text = "Same subfolders in the .dyn folder";
            mirrorBox.Checked = false;      // (/NILESWAN/DYN is one folder: the plugins look there by the name alone)
            mirrorBox.SetBounds(255, 72, 240, 22);
            listBtn.Text = "Reload list";
            listBtn.SetBounds(650, 71, 100, 25);
            listBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right;
            listBtn.Click += delegate { listed = null; Fill(); };

            list.SetBounds(10, 102, 740, 270);
            list.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right | AnchorStyles.Bottom;
            list.View = View.Details;
            list.CheckBoxes = true;
            list.FullRowSelect = true;
            list.Columns.Add("Game", 440);
            list.Columns.Add("Type", 60);
            list.Columns.Add(".dyn beside it", 100);
            list.Columns.Add("Result", 130);
            list.ItemChecked += delegate { Count(); };
            list.KeyDown += (s, ev) =>
            {
                // (space checks or clears every selected game)
                if (ev.KeyCode == Keys.Space && list.SelectedItems.Count > 1)
                {
                    bool on = !list.SelectedItems[0].Checked;
                    foreach (ListViewItem it in list.SelectedItems) it.Checked = on;
                    ev.Handled = true;
                    ev.SuppressKeyPress = true;
                }
            };

            allBtn.Text = "Check all";
            allBtn.SetBounds(10, 380, 90, 26);
            allBtn.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            allBtn.Click += delegate { foreach (ListViewItem it in list.Items) it.Checked = true; };
            noneBtn.Text = "Check none";
            noneBtn.SetBounds(105, 380, 90, 26);
            noneBtn.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            noneBtn.Click += delegate { foreach (ListViewItem it in list.Items) it.Checked = false; };
            countLbl.SetBounds(205, 385, 300, 20);
            countLbl.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;

            var lbl3 = new Label { Text = "Frames:", AutoSize = true, Location = new Point(10, 418), Anchor = AnchorStyles.Bottom | AnchorStyles.Left };
            framesBox.SetBounds(65, 414, 80, 23);
            framesBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            framesBox.Minimum = 300; framesBox.Maximum = 60000; framesBox.Increment = 500; framesBox.Value = 3000;
            var lbl4 = new Label { Text = "Passes:", AutoSize = true, Location = new Point(155, 418), Anchor = AnchorStyles.Bottom | AnchorStyles.Left };
            passesBox.SetBounds(205, 414, 50, 23);
            passesBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            passesBox.Minimum = 1; passesBox.Maximum = 8; passesBox.Value = 1;
            var lbl5 = new Label { Text = "Max blocks:", AutoSize = true, Location = new Point(265, 418), Anchor = AnchorStyles.Bottom | AnchorStyles.Left };
            maxBox.SetBounds(335, 414, 65, 23);
            maxBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            maxBox.Minimum = 0; maxBox.Maximum = 16000; maxBox.Increment = 250; maxBox.Value = 0;
            oldBox.Text = "Played .dyn first";
            oldBox.Checked = true;
            oldBox.SetBounds(410, 415, 125, 22);
            oldBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            staticBox.Text = "Static walk too (slower game)";
            staticBox.SetBounds(540, 415, 215, 22);
            staticBox.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;

            goBtn.Text = "Make .dyn";
            goBtn.SetBounds(10, 446, 110, 28);
            goBtn.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            goBtn.Click += delegate { Go(); };
            stopBtn.Text = "Stop";
            stopBtn.SetBounds(125, 446, 80, 28);
            stopBtn.Anchor = AnchorStyles.Bottom | AnchorStyles.Left;
            stopBtn.Enabled = false;
            stopBtn.Click += delegate { stop = true; };
            bar.SetBounds(215, 449, 535, 22);
            bar.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;

            log.Multiline = true;
            log.ReadOnly = true;
            log.ScrollBars = ScrollBars.Vertical;
            log.SetBounds(10, 482, 740, 108);
            log.Anchor = AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
            log.Font = new Font(FontFamily.GenericMonospace, 8.5f);

            Controls.AddRange(new Control[] { lbl1, srcBox, srcBtn, lbl2, dstBox, dstBtn, subBox, mirrorBox, listBtn, list,
                allBtn, noneBtn, countLbl, lbl3, framesBox, lbl4, passesBox, lbl5, maxBox, oldBox, staticBox, goBtn, stopBtn, bar, log });
            srcBox.Leave += delegate { Fill(); };
            FormClosing += (s, ev) => { if (running) { stop = true; ev.Cancel = true; } else settings.Save(); };
            // (GbDyn.cfg beside the program: the folders and the choices of the last time)
            settings = new ToolSettings(this);
            settings.Add("games", srcBox); settings.Add("dyn", dstBox); settings.Add("subfolders", subBox); settings.Add("mirror", mirrorBox);
            settings.Add("frames", framesBox); settings.Add("passes", passesBox); settings.Add("max", maxBox);
            settings.Add("played", oldBox); settings.Add("static", staticBox);
            settings.Load();
            Fill();
        }

        void Pick(TextBox box, bool isSrc)
        {
            using (var d = new FolderBrowserDialog())
            {
                d.SelectedPath = Directory.Exists(box.Text) ? box.Text : "";
                d.Description = isSrc ? "The folder of the Game Boy games" : "The folder the .dyn files go in";
                if (d.ShowDialog(this) != DialogResult.OK) return;
                box.Text = d.SelectedPath;
                if (isSrc) Fill();
            }
        }

        string listed;
        void Fill()
        {
            string src = srcBox.Text.Trim();
            string key = src + "|" + subBox.Checked;
            if (running || key == listed) return;
            listed = key;
            list.BeginUpdate();
            list.Items.Clear();
            if (Directory.Exists(src))
            {
                var files = new List<string>();
                try
                {
                    foreach (string p in Directory.GetFiles(src, "*", subBox.Checked ? SearchOption.AllDirectories : SearchOption.TopDirectoryOnly))
                        if (DynCompiler.IsGame(p)) files.Add(p);
                }
                catch (Exception e) { Log("The list: " + e.Message); }
                files.Sort(StringComparer.OrdinalIgnoreCase);
                foreach (string p in files)
                {
                    var it = new ListViewItem(Rel(src, p));
                    it.SubItems.Add(Path.GetExtension(p).TrimStart(new char[] { '.' }).ToLowerInvariant());
                    it.SubItems.Add(File.Exists(Path.Combine(Path.GetDirectoryName(p), DynCompiler.DynName(p))) ? "yes" : "");
                    it.SubItems.Add("");
                    it.Tag = p;
                    it.Checked = true;
                    list.Items.Add(it);
                }
            }
            list.EndUpdate();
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
            countLbl.Text = string.Format("{0} of {1} games checked", list.CheckedItems.Count, list.Items.Count);
        }

        void Log(string s)
        {
            if (InvokeRequired) { BeginInvoke(new Action<string>(Log), s); return; }
            log.AppendText(s + Environment.NewLine);
        }

        void Go()
        {
            string src = srcBox.Text.Trim(), dst = dstBox.Text.Trim();
            if (!Directory.Exists(src)) { MessageBox.Show(this, "Choose the games' folder.", Text); return; }
            if (dst.Length == 0) { MessageBox.Show(this, "Choose the folder for the .dyn files.", Text); return; }
            var jobs = new List<ListViewItem>();
            foreach (ListViewItem it in list.CheckedItems) jobs.Add(it);
            if (jobs.Count == 0) { MessageBox.Show(this, "Check at least one game.", Text); return; }
            settings.Save();
            var o = new DynOptions
            {
                Frames = (int) framesBox.Value,
                Passes = (int) passesBox.Value,
                MaxBlocks = (int) maxBox.Value,
                UseOld = oldBox.Checked,
                Static = staticBox.Checked
            };
            bool mirror = mirrorBox.Checked;
            running = true;
            stop = false;
            SetBusy(true);
            bar.Value = 0;
            // where each goes; two games that would write the same .dyn: the second left out
            var paths = new List<string>();
            var outs = new List<string>();
            var taken = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            var kept = new List<ListViewItem>();
            foreach (var it in jobs)
            {
                string rom = (string) it.Tag, outp;
                try
                {
                    string rel = mirror ? Path.GetDirectoryName(Rel(src, rom)) : "";
                    outp = Path.GetFullPath(Path.Combine(Path.Combine(dst, rel ?? ""), DynCompiler.DynName(rom)));
                }
                catch (Exception e)
                {
                    Log(Path.GetFileName(rom) + ": " + e.Message);
                    it.SubItems[3].Text = "failed";
                    continue;
                }
                string other = OtherGame(outp, rom);
                if (other != null)
                {
                    Log(Path.GetFileName(rom) + ": left out, its .dyn would replace the one of " + other);
                    it.SubItems[3].Text = "same name";
                    continue;
                }
                if (taken.TryGetValue(outp, out other))
                {
                    Log(Path.GetFileName(rom) + ": left out, its .dyn would be the one of " + other);
                    it.SubItems[3].Text = "same name";
                    continue;
                }
                taken[outp] = Rel(src, rom);
                paths.Add(rom);
                outs.Add(outp);
                kept.Add(it);
                it.SubItems[3].Text = "...";
            }
            int before = jobs.Count;
            jobs = kept;
            if (jobs.Count == 0) { running = false; SetBusy(false); return; }
            bar.Maximum = jobs.Count;
            Log(string.Format("{0} games, {1} frames each, {2} passes, to {3}", jobs.Count, o.Frames, o.Passes, dst));
            int done = 0, ok = 0;
            var results = new List<DynResult>();
            int leftOut = before - jobs.Count;
            var t = new Thread(() =>
            {
                var po = new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount - 1) };
                Parallel.For(0, paths.Count, po, (i, state) =>
                {
                    if (stop) { state.Stop(); return; }
                    string rom = paths[i];
                    DynResult r;
                    try { r = DynCompiler.Compile(rom, outs[i], o, () => stop); }
                    catch (Exception e) { r = new DynResult { Rom = rom, Error = e.Message }; }
                    Interlocked.Increment(ref done);
                    if (r.Error == null) Interlocked.Increment(ref ok);
                    lock (results) results.Add(r);
                    Log(r.ToString());
                    var item = jobs[i];
                    BeginInvoke(new Action(() =>
                    {
                        item.SubItems[3].Text = r.Error == null ? r.Total + " blocks" + (r.Hang != null ? ", astray" : "") : r.Refused ? "refused" : "failed";
                        bar.Value = Math.Min(bar.Maximum, done);
                    }));
                });
                BeginInvoke(new Action(() =>
                {
                    Log(string.Format("Done: {0} .dyn written, {1} not{2}.", ok, done - ok, stop ? " (stopped)" : ""));
                    if (results.Count + leftOut > 1) Log(DynCompiler.Summary(results, leftOut));
                    foreach (var it in jobs) if (it.SubItems[3].Text == "...") it.SubItems[3].Text = "";
                    running = false;
                    SetBusy(false);
                }));
            });
            t.IsBackground = true;
            t.Start();
        }

        // a game beside where the .dyn goes, by its name, that is not this
        // one: the .dyn there is that game's
        internal static string OtherGame(string outp, string rom)
        {
            string dir = Path.GetDirectoryName(outp), name = Path.GetFileNameWithoutExtension(outp);
            foreach (string e in DynCompiler.Extensions)
            {
                string g = Path.Combine(dir, name + e);
                if (File.Exists(g) && !string.Equals(Path.GetFullPath(g), Path.GetFullPath(rom), StringComparison.OrdinalIgnoreCase))
                    return Path.GetFileName(g);
            }
            return null;
        }

        void SetBusy(bool on)
        {
            foreach (Control c in new Control[] { srcBox, dstBox, srcBtn, dstBtn, listBtn, subBox, mirrorBox, oldBox, staticBox,
                framesBox, passesBox, maxBox, allBtn, noneBtn, goBtn, list }) c.Enabled = !on;
            stopBtn.Enabled = on;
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
            var o = new DynOptions();
            string outDir = null;
            bool rec = false;
            var inputs = new List<string>();
            for (int i = 1; i < args.Length; i++)
            {
                string s = args[i];
                if (s == "-frames") o.Frames = int.Parse(args[++i]);
                else if (s == "-passes") o.Passes = int.Parse(args[++i]);
                else if (s == "-max") o.MaxBlocks = int.Parse(args[++i]);
                else if (s == "-static") o.Static = true;
                else if (s == "-noold") o.UseOld = false;
                else if (s == "-r") rec = true;
                else if (outDir == null) outDir = s;
                else inputs.Add(s);
            }
            if (outDir == null || inputs.Count == 0)
            {
                Console.Error.WriteLine("GbDyn.exe -cli <out folder> <game or folder> ... [-frames N] [-passes N] [-max N] [-static] [-noold] [-r]");
                return 2;
            }
            var roms = new List<string>();
            foreach (string p in inputs)
            {
                if (Directory.Exists(p))
                {
                    foreach (string f in Directory.GetFiles(p, "*", rec ? SearchOption.AllDirectories : SearchOption.TopDirectoryOnly))
                        if (DynCompiler.IsGame(f)) roms.Add(f);
                }
                else roms.Add(p);
            }
            int bad = 0, leftOut = 0;
            var results = new List<DynResult>();
            var taken = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            foreach (string rom in roms)
            {
                string outp = Path.Combine(outDir, DynCompiler.DynName(rom));
                string other = MainForm.OtherGame(outp, rom);
                if (other != null)
                {
                    Console.WriteLine(Path.GetFileName(rom) + ": left out, its .dyn would replace the one of " + other);
                    bad++;
                    leftOut++;
                    continue;
                }
                if (!taken.Add(outp))
                {
                    Console.WriteLine(Path.GetFileName(rom) + ": left out, another game's .dyn has its name");
                    bad++;
                    leftOut++;
                    continue;
                }
                DynResult r;
                try { r = DynCompiler.Compile(rom, outp, o, null); }
                catch (Exception e) { r = new DynResult { Rom = rom, Error = e.Message }; }
                if (r.Error != null) bad++;
                results.Add(r);
                Console.WriteLine(r);
            }
            if (results.Count + leftOut > 1) Console.WriteLine(DynCompiler.Summary(results, leftOut));
            return bad == 0 ? 0 : 1;
        }
    }
}
