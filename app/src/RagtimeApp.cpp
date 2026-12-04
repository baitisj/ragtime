#include <cstdio>
#include <cstring>

#include <wx/cmdline.h>
#include <wx/fileconf.h>
#include <wx/socket.h>
#include <wx/wx.h>

#include "Language.h"
#include "MainFrame.h"
#include "Prefs.h"
#include "QuitSignal.h"
#include "Theme.h"
#include "ragtime/Version.h"

class RagtimeApp : public wxApp
{
public:
    bool OnInit() override
    {
        SetAppName("Ragtime");
        if (!wxApp::OnInit())
            return false;
        // The operator's language, once --config has said where the
        // settings are and before any window has words.
        setUpLanguage();

        // wxSocket wants initialising on the main thread before any socket.
        wxSocketBase::Initialize();
        // Light or dark, as the operator last picked (the desktop's until then).
        // Before the first window: on Windows, wx's dark mode is off unless
        // asked for, so System is asked for too.
        int theme = loadInt(keys::THEME, (int)ThemeChoice::System);
        if (theme < (int)ThemeChoice::System || theme > (int)ThemeChoice::Dark) theme = (int)ThemeChoice::System;
        applyTheme((ThemeChoice)theme);
        auto* frame = new MainFrame();
        frame->Show();
        // kill, Ctrl+C and a closed terminal close it as the close box does.
        watchQuitSignals();
        return true;
    }

    int OnExit() override
    {
        wxSocketBase::Shutdown();
        return wxApp::OnExit();
    }

    void OnInitCmdLine(wxCmdLineParser& parser) override
    {
        wxApp::OnInitCmdLine(parser);
        parser.AddOption("", "config", _("keep settings in this file instead of the usual place "
                                       "(two Ragtimes on one computer, a test bench)"),
                         wxCMD_LINE_VAL_STRING);
        parser.AddOption("", "plugin", _("run the plugin in this folder, on for this run (docs/PLUGINS.md); "
                                       "may be given more than once"),
                         wxCMD_LINE_VAL_STRING);
        parser.AddSwitch("", "version", _("print the version and quit"));
    }

    bool OnCmdLineParsed(wxCmdLineParser& parser) override
    {
        if (parser.Found("version"))
        {
            std::printf("Ragtime %s\n", ragtime::versionString());
            return false;
        }
        wxString path;
        if (parser.Found("config", &path))
        {
            setConfigPath(std::string(path.utf8_str()));
            delete wxConfigBase::Set(new wxFileConfig("Ragtime", wxEmptyString, path, wxEmptyString,
                                                      wxCONFIG_USE_LOCAL_FILE));
        }
        // Each --plugin, in the order given.
        for (const wxCmdLineArg& arg : parser.GetArguments())
        {
            if (arg.GetKind() == wxCMD_LINE_OPTION && arg.GetLongName() == "plugin")
                addDevPlugin(std::string(arg.GetStrVal().utf8_str()));
        }
        return wxApp::OnCmdLineParsed(parser);
    }
};

#ifdef __WXMSW__
wxIMPLEMENT_APP(RagtimeApp);
#else
wxIMPLEMENT_APP_NO_MAIN(RagtimeApp);

// --version is answered before wxEntry, because GTK needs a display to start
// and CI has none.
int main(int argc, char** argv)
{
    for (int i = 1; i < argc; i++)
    {
        if (std::strcmp(argv[i], "--version") == 0)
        {
            std::printf("Ragtime %s\n", ragtime::versionString());
            return 0;
        }
    }
    return wxEntry(argc, argv);
}
#endif
