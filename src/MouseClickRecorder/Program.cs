using MouseClickRecorder.Infrastructure;
using MouseClickRecorder.UI;

namespace MouseClickRecorder;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        using var singleInstance = new SingleInstanceGuard();
        if (!singleInstance.IsPrimaryInstance)
            return;

        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);

        Application.Run(new TrayAppContext(singleInstance));
    }
}
