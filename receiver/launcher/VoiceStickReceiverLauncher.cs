using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Windows.Forms;

internal static class VoiceStickReceiverLauncher
{
    [STAThread]
    private static int Main(string[] args)
    {
        string appDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);
        if (String.IsNullOrEmpty(appDir))
        {
            appDir = Environment.CurrentDirectory;
        }

        string mainPy = Path.Combine(appDir, "main.py");
        if (!File.Exists(mainPy))
        {
            MessageBox.Show(
                "main.py was not found next to VoiceStickReceiver.exe.",
                "VoiceStick Receiver",
                MessageBoxButtons.OK,
                MessageBoxIcon.Error
            );
            return 1;
        }

        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new ReceiverForm(appDir, mainPy, ResolvePython(appDir)));
        return 0;
    }

    private static string ResolvePython(string appDir)
    {
        string python = Path.Combine(appDir, @"venv\Scripts\python.exe");
        if (File.Exists(python))
        {
            return python;
        }

        return "python.exe";
    }
}

internal sealed class ReceiverForm : Form
{
    private readonly string appDir;
    private readonly string mainPy;
    private readonly string pythonExe;

    private readonly Panel statusBadge;
    private readonly Label statusDot;
    private readonly Label statusText;
    private readonly Button startButton;
    private readonly TextBox historyFirst;
    private readonly TextBox historySecond;
    private readonly Button copyFirstButton;
    private readonly Button copySecondButton;
    private readonly ComboBox providerCombo;
    private readonly CheckBox stripFinalPeriodCheck;

    private readonly List<string> history = new List<string>();
    private string selectedProviderValue = "aliyun_paraformer";
    private bool stripFinalPeriodEnabled = true;
    private volatile bool running;
    private Thread worker;
    private Process currentProcess;

    public ReceiverForm(string appDir, string mainPy, string pythonExe)
    {
        this.appDir = appDir;
        this.mainPy = mainPy;
        this.pythonExe = pythonExe;

        Text = "VoiceStick";
        ClientSize = new Size(720, 520);
        FormBorderStyle = FormBorderStyle.FixedSingle;
        MaximizeBox = false;
        BackColor = Color.FromArgb(243, 243, 243);
        Font = new Font("Segoe UI", 9f);
        StartPosition = FormStartPosition.CenterScreen;

        Label title = AddLabel(this, "Voice Input", 32, 24, 220, 34, 21f, true, Color.FromArgb(31, 31, 31));
        AddLabel(this, "Hold the StickS3 front button to speak. Release to paste at the cursor.", 34, 62, 470, 22, 9.5f, false, Color.FromArgb(96, 96, 96));

        statusBadge = new Panel();
        statusBadge.Location = new Point(582, 32);
        statusBadge.Size = new Size(104, 28);
        statusBadge.BackColor = Color.FromArgb(232, 244, 255);
        statusDot = new Label();
        statusDot.Text = "O";
        statusDot.Location = new Point(14, 0);
        statusDot.Size = new Size(14, 28);
        statusDot.Font = new Font("Segoe UI", 9f);
        statusDot.TextAlign = ContentAlignment.MiddleCenter;
        statusDot.BackColor = statusBadge.BackColor;
        statusText = new Label();
        statusText.Text = "Ready";
        statusText.Location = new Point(31, 0);
        statusText.Size = new Size(68, 28);
        statusText.Font = new Font("Segoe UI", 9.5f);
        statusText.TextAlign = ContentAlignment.MiddleLeft;
        statusText.BackColor = statusBadge.BackColor;
        statusBadge.Controls.Add(statusDot);
        statusBadge.Controls.Add(statusText);
        Controls.Add(statusBadge);
        SetStatus("Ready");

        Panel control = AddSection(this, "Receiver Control", 32, 104, 656, 104);
        AddLabel(control, "Run in the background, record while held, then transcribe and paste.", 0, 43, 420, 22, 9f, false, Color.FromArgb(96, 96, 96));

        startButton = new Button();
        startButton.Text = "Start";
        startButton.Location = new Point(528, 35);
        startButton.Size = new Size(128, 38);
        startButton.Font = new Font("Segoe UI", 10f, FontStyle.Bold);
        startButton.Click += delegate { ToggleRunning(); };
        control.Controls.Add(startButton);

        Panel historyGroup = AddSection(this, "Recent Transcripts", 32, 232, 656, 154);
        historyFirst = AddHistoryTextBox(historyGroup, 0, 36, Color.FromArgb(31, 31, 31));
        copyFirstButton = AddCopyButton(historyGroup, 570, 34, delegate { CopyHistory(0); });
        historySecond = AddHistoryTextBox(historyGroup, 0, 86, Color.FromArgb(96, 96, 96));
        copySecondButton = AddCopyButton(historyGroup, 570, 84, delegate { CopyHistory(1); });
        RenderHistory();

        Panel settings = AddSection(this, "ASR Settings", 32, 410, 656, 78);
        AddLabel(settings, "ASR", 0, 38, 72, 24, 9.5f, false, Color.FromArgb(31, 31, 31));

        providerCombo = new ComboBox();
        providerCombo.Location = new Point(96, 35);
        providerCombo.Size = new Size(210, 28);
        providerCombo.DropDownStyle = ComboBoxStyle.DropDownList;
        providerCombo.Font = new Font("Segoe UI", 9.5f);
        providerCombo.Items.Add("Alibaba Paraformer");
        providerCombo.Items.Add("OpenAI");
        providerCombo.Items.Add("Mock");
        providerCombo.Items.Add("Volcengine");
        providerCombo.SelectedIndex = 0;
        providerCombo.SelectedIndexChanged += delegate { selectedProviderValue = ProviderValueFromLabel(Convert.ToString(providerCombo.SelectedItem)); };
        settings.Controls.Add(providerCombo);

        stripFinalPeriodCheck = new CheckBox();
        stripFinalPeriodCheck.Text = "Strip final period";
        stripFinalPeriodCheck.Location = new Point(340, 37);
        stripFinalPeriodCheck.Size = new Size(116, 24);
        stripFinalPeriodCheck.Checked = true;
        stripFinalPeriodCheck.Font = new Font("Segoe UI", 9.5f);
        stripFinalPeriodCheck.CheckedChanged += delegate { stripFinalPeriodEnabled = stripFinalPeriodCheck.Checked; };
        settings.Controls.Add(stripFinalPeriodCheck);

        Button settingsButton = new Button();
        settingsButton.Text = "Settings...";
        settingsButton.Location = new Point(566, 33);
        settingsButton.Size = new Size(62, 30);
        settingsButton.Click += delegate { MessageBox.Show("Settings panel is not implemented yet.", "VoiceStick", MessageBoxButtons.OK, MessageBoxIcon.Information); };
        settings.Controls.Add(settingsButton);

        FormClosing += delegate { StopWorker(); };
    }

    private static Label AddLabel(Control parent, string text, int x, int y, int w, int h, float size, bool bold, Color color)
    {
        Label label = new Label();
        label.Text = text;
        label.Location = new Point(x, y);
        label.Size = new Size(w, h);
        label.Font = new Font("Microsoft YaHei UI", size, bold ? FontStyle.Bold : FontStyle.Regular);
        label.ForeColor = color;
        label.BackColor = parent.BackColor;
        label.AutoEllipsis = true;
        parent.Controls.Add(label);
        return label;
    }

    private static Panel AddSection(Control parent, string text, int x, int y, int w, int h)
    {
        Panel section = new Panel();
        section.Location = new Point(x, y);
        section.Size = new Size(w, h);
        section.BackColor = parent.BackColor;
        parent.Controls.Add(section);

        AddLabel(section, text, 0, 0, 220, 24, 9.5f, true, Color.FromArgb(31, 31, 31));
        return section;
    }

    private static TextBox AddHistoryTextBox(Control parent, int x, int y, Color color)
    {
        Panel border = new Panel();
        border.Location = new Point(x, y);
        border.Size = new Size(540, 26);
        border.BackColor = Color.FromArgb(190, 190, 190);
        parent.Controls.Add(border);

        TextBox box = new TextBox();
        box.Location = new Point(1, 1);
        box.Size = new Size(538, 24);
        box.ReadOnly = true;
        box.BorderStyle = BorderStyle.None;
        box.BackColor = Color.White;
        box.ForeColor = color;
        box.Font = new Font("Microsoft YaHei UI", 9.5f);
        border.Controls.Add(box);
        return box;
    }

    private static Button AddCopyButton(Control parent, int x, int y, EventHandler handler)
    {
        Button button = new Button();
        button.Text = "Copy";
        button.Location = new Point(x, y);
        button.Size = new Size(58, 30);
        button.Click += handler;
        parent.Controls.Add(button);
        return button;
    }

    private void ToggleRunning()
    {
        if (running)
        {
            StopWorker();
            return;
        }

        running = true;
        selectedProviderValue = ProviderValueFromLabel(Convert.ToString(providerCombo.SelectedItem));
        stripFinalPeriodEnabled = stripFinalPeriodCheck.Checked;
        startButton.Text = "Stop";
        SetStatus("Starting");
        worker = new Thread(WorkerLoop);
        worker.IsBackground = true;
        worker.Start();
    }

    private void StopWorker()
    {
        running = false;
        KillCurrentProcess();
        startButton.Text = "Start";
        SetStatus("Ready");
    }

    private void WorkerLoop()
    {
        while (running)
        {
            RunResult result = RunOneTranscription();
            if (!running)
            {
                break;
            }

            if (result.Success)
            {
                string transcript = result.Transcript;
                BeginInvoke((Action)delegate
                {
                    if (!String.IsNullOrWhiteSpace(transcript))
                    {
                        history.Insert(0, transcript.Trim());
                        while (history.Count > 2)
                        {
                            history.RemoveAt(history.Count - 1);
                        }
                        RenderHistory();
                    }
                    SetStatus("Connected");
                });
            }
            else
            {
                string message = result.ErrorMessage;
                BeginInvoke((Action)delegate
                {
                    SetStatus("Error");
                    if (!String.IsNullOrWhiteSpace(message))
                    {
                        history.Insert(0, message.Trim());
                        while (history.Count > 2)
                        {
                            history.RemoveAt(history.Count - 1);
                        }
                        RenderHistory();
                    }
                });
                Thread.Sleep(1500);
            }
        }

        BeginInvoke((Action)delegate
        {
            startButton.Text = "Start";
            SetStatus("Ready");
        });
    }

    private RunResult RunOneTranscription()
    {
        BeginInvoke((Action)delegate { SetStatus("Connecting"); });

        ProcessStartInfo startInfo = new ProcessStartInfo();
        startInfo.FileName = pythonExe;
        startInfo.Arguments = BuildPythonArguments();
        startInfo.WorkingDirectory = appDir;
        startInfo.UseShellExecute = false;
        startInfo.CreateNoWindow = true;
        startInfo.RedirectStandardOutput = true;
        startInfo.RedirectStandardError = true;
        startInfo.StandardOutputEncoding = Encoding.UTF8;
        startInfo.StandardErrorEncoding = Encoding.UTF8;
        startInfo.EnvironmentVariables["PYTHONIOENCODING"] = "utf-8";

        List<string> stdout = new List<string>();
        StringBuilder stderr = new StringBuilder();

        try
        {
            using (Process process = new Process())
            {
                process.StartInfo = startInfo;
                currentProcess = process;
                process.OutputDataReceived += delegate(object sender, DataReceivedEventArgs e)
                {
                    if (e.Data == null)
                    {
                        return;
                    }
                    lock (stdout)
                    {
                        stdout.Add(e.Data);
                    }
                    if (e.Data.StartsWith("Ready:"))
                    {
                        BeginInvoke((Action)delegate { SetStatus("Connected"); });
                    }
                    else if (e.Data.StartsWith("Captured "))
                    {
                        BeginInvoke((Action)delegate { SetStatus("Working"); });
                    }
                };
                process.ErrorDataReceived += delegate(object sender, DataReceivedEventArgs e)
                {
                    if (e.Data != null)
                    {
                        stderr.AppendLine(e.Data);
                    }
                };
                process.Start();
                process.BeginOutputReadLine();
                process.BeginErrorReadLine();
                process.WaitForExit();
                currentProcess = null;

                if (process.ExitCode != 0)
                {
                    return RunResult.Fail(FirstNonEmpty(stderr.ToString(), "Transcription failed."));
                }

                return RunResult.Ok(FindTranscript(stdout));
            }
        }
        catch (Exception ex)
        {
            currentProcess = null;
            if (!running)
            {
                return RunResult.Fail("");
            }
            return RunResult.Fail(ex.Message);
        }
    }

    private string BuildPythonArguments()
    {
        StringBuilder builder = new StringBuilder();
        builder.Append(Quote(mainPy));
        builder.Append(" ptt --duration 3600 --timeout 8 --provider ");
        builder.Append(Quote(selectedProviderValue));
        if (!stripFinalPeriodEnabled)
        {
            builder.Append(" --keep-final-period");
        }
        return builder.ToString();
    }

    private static string ProviderValueFromLabel(string label)
    {
        if (label == "OpenAI")
        {
            return "openai";
        }
        if (label == "Mock")
        {
            return "mock";
        }
        if (label == "Volcengine")
        {
            return "volcengine";
        }
        return "aliyun_paraformer";
    }

    private static string FindTranscript(List<string> lines)
    {
        lock (lines)
        {
            for (int index = lines.Count - 1; index >= 0; index--)
            {
                string line = lines[index].Trim();
                if (String.IsNullOrEmpty(line))
                {
                    continue;
                }
                if (line == "Pasted." || line.StartsWith("VoiceStick PTT ready:") ||
                    line.StartsWith("Ready:") || line.StartsWith("Captured ") ||
                    line.StartsWith("warning:") || line.StartsWith("state_notifications:"))
                {
                    continue;
                }
                return line;
            }
        }
        return "";
    }

    private void RenderHistory()
    {
        historyFirst.Text = history.Count > 0 ? history[0] : "";
        historySecond.Text = history.Count > 1 ? history[1] : "";
        copyFirstButton.Enabled = history.Count > 0;
        copySecondButton.Enabled = history.Count > 1;
    }

    private void CopyHistory(int index)
    {
        if (index >= history.Count)
        {
            return;
        }
        Clipboard.SetText(history[index]);
        SetStatus("Copied");
    }

    private void SetStatus(string status)
    {
        string display = status;
        Color color = Color.FromArgb(0, 103, 192);
        if (status == "Error")
        {
            color = Color.FromArgb(209, 52, 56);
        }

        statusDot.ForeColor = color;
        statusText.Text = display;
        statusText.ForeColor = color;
        statusBadge.BackColor = status == "Error" ? Color.FromArgb(255, 235, 235) : Color.FromArgb(232, 244, 255);
        statusDot.BackColor = statusBadge.BackColor;
        statusText.BackColor = statusBadge.BackColor;
    }

    private void KillCurrentProcess()
    {
        try
        {
            Process process = currentProcess;
            if (process != null && !process.HasExited)
            {
                process.Kill();
            }
        }
        catch
        {
        }
    }

    private static string FirstNonEmpty(string primary, string fallback)
    {
        if (!String.IsNullOrWhiteSpace(primary))
        {
            return primary.Trim();
        }
        return fallback;
    }

    private static string Quote(string value)
    {
        if (String.IsNullOrEmpty(value))
        {
            return "\"\"";
        }

        StringBuilder builder = new StringBuilder();
        builder.Append('"');

        int backslashes = 0;
        foreach (char ch in value)
        {
            if (ch == '\\')
            {
                backslashes++;
                continue;
            }

            if (ch == '"')
            {
                builder.Append('\\', backslashes * 2 + 1);
                builder.Append('"');
                backslashes = 0;
                continue;
            }

            if (backslashes > 0)
            {
                builder.Append('\\', backslashes);
                backslashes = 0;
            }
            builder.Append(ch);
        }

        if (backslashes > 0)
        {
            builder.Append('\\', backslashes * 2);
        }

        builder.Append('"');
        return builder.ToString();
    }
}

internal sealed class RunResult
{
    public bool Success { get; private set; }
    public string Transcript { get; private set; }
    public string ErrorMessage { get; private set; }

    public static RunResult Ok(string transcript)
    {
        return new RunResult { Success = true, Transcript = transcript ?? "", ErrorMessage = "" };
    }

    public static RunResult Fail(string errorMessage)
    {
        return new RunResult { Success = false, Transcript = "", ErrorMessage = errorMessage ?? "" };
    }
}
