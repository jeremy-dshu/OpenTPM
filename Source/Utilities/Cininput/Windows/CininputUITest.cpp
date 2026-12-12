// Compile-only test harness: the production entry point and live store are excluded.
#if !defined(KEYKEY_CININPUT_UI_TEST) || !defined(KEYKEY_TSF_STORAGE_TEST) || !defined(KEYKEY_CIN_LOCAL_UPDATE_TEST)
#error This UI harness requires the isolated storage and settings implementations.
#endif
#include "Cininput.cpp"
#undef GetTempPath

ref class CloseTestDriver sealed
{
public:
    CloseTestDriver(int method, int action) : _action(action)
    {
        _form = gcnew LocalCinUpdateForm();
        for each (Control^ control in _form->Controls) {
            ComboBox^ methods = dynamic_cast<ComboBox^>(control);
            if (methods) methods->SelectedIndex = method;
        }
        _timer = gcnew Timer();
        _timer->Interval = 150;
        _timer->Tick += gcnew EventHandler(this, &CloseTestDriver::OnTick);
        _form->Shown += gcnew EventHandler(this, &CloseTestDriver::OnShown);
        _form->FormClosed += gcnew FormClosedEventHandler(this,
            &CloseTestDriver::OnClosed);
    }

    bool Run()
    {
        Application::Run(_form);
        _timer->Stop();
        delete _timer;
        return _closedByAction && _form->IsDisposed && !_timedOut;
    }

private:
    LocalCinUpdateForm^ _form;
    Timer^ _timer;
    int _action;
    bool _sent;
    bool _timedOut;
    bool _closedByAction;

    void OnShown(Object^, EventArgs^) { _timer->Start(); }
    void OnClosed(Object^, FormClosedEventArgs^) { _closedByAction = !_timedOut; }
    void OnTick(Object^, EventArgs^)
    {
        if (_sent) {
            _timedOut = true;
            _form->Close();
            return;
        }
        _sent = true;
        if (_action == 0)
            safe_cast<Button^>(_form->CancelButton)->PerformClick();
        else if (_action == 1) {
            Message key = Message::Create(_form->Handle, WM_KEYDOWN,
                IntPtr(VK_ESCAPE), IntPtr::Zero);
            _form->PreProcessMessage(key);
        }
        else
            SendMessageW(static_cast<HWND>(_form->Handle.ToPointer()),
                WM_SYSCOMMAND, SC_CLOSE, 0);
    }
};

int RunCloseTests()
{
    String^ root = Path::Combine(AppDomain::CurrentDomain->BaseDirectory,
        L"close-test-store");
    String^ tables = Path::Combine(root, L"Tables");
    Directory::CreateDirectory(tables);
    String^ settings = L"Software\\OpenTPM\\Tests\\CinLocalUpdateClose\\" +
        Guid::NewGuid().ToString(L"B");
    pin_ptr<const wchar_t> nativeTables = PtrToStringChars(tables);
    pin_ptr<const wchar_t> nativeSettings = PtrToStringChars(settings);
    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(nativeTables);
    KeyKeyTSF::SetLocalCinUpdateTestSettings(nativeSettings);
    g_moduleInstance = GetModuleHandleW(nullptr);
    Application::EnableVisualStyles();
    Application::SetCompatibleTextRenderingDefault(false);
    Collections::Generic::List<String^>^ results =
        gcnew Collections::Generic::List<String^>();
    cli::array<String^>^ actions = { L"button", L"Escape", L"X" };
    int failures = 0;
    for (int method = 0; method < 2; ++method) {
        for (int action = 0; action < actions->Length; ++action) {
            CloseTestDriver^ test = gcnew CloseTestDriver(method, action);
            const bool passed = test->Run();
            results->Add(String::Format(L"method={0} action={1} {2}", method,
                actions[action], passed ? L"PASS" : L"FAIL"));
            if (!passed) ++failures;
        }
    }
    results->Add(String::Format(L"cases=6 failures={0}", failures));
    File::WriteAllLines(Path::Combine(AppDomain::CurrentDomain->BaseDirectory,
        L"close-test-results.txt"), results);
    return failures ? 1 : 0;
}

int __cdecl RunUiTest()
{
    cli::array<String^>^ commandLine = Environment::GetCommandLineArgs();
    cli::array<String^>^ arguments = gcnew cli::array<String^>(commandLine->Length - 1);
    Array::Copy(commandLine, 1, arguments, 0, arguments->Length);
    if (arguments->Length != 1) return 2;
    if (arguments[0] == L"/close-test") return RunCloseTests();
    if (arguments[0] == L"/entry-test") {
        KeyKeyTSF::SetLocalCinUpdateTestSettings(L"StartupSmokeTest");
        KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(L"");
        return Threading::Thread::CurrentThread->GetApartmentState() ==
            Threading::ApartmentState::STA ? 0 : 2;
    }
    String^ prefix = L"OpenTPM-CinLocalUpdate-";
    String^ root = Path::GetFullPath(arguments[0]);
    String^ name = Path::GetFileName(root);
    Guid identifier;
    if (!String::Equals(Path::GetDirectoryName(root)->TrimEnd('\\'),
            Path::GetTempPath()->TrimEnd('\\'), StringComparison::OrdinalIgnoreCase) ||
        !name->StartsWith(prefix, StringComparison::Ordinal) ||
        !Guid::TryParse(name->Substring(prefix->Length), identifier) ||
        !Directory::Exists(Path::Combine(root, L"Tables"))) return 2;
    String^ tables = Path::Combine(root, L"Tables");
    String^ settings = L"Software\\OpenTPM\\Tests\\CinLocalUpdateUI\\" + identifier.ToString(L"B");
    pin_ptr<const wchar_t> nativeTables = PtrToStringChars(tables);
    pin_ptr<const wchar_t> nativeSettings = PtrToStringChars(settings);
    KeyKeyTSF::CinTableStorage::SetTestManagedDirectory(nativeTables);
    KeyKeyTSF::SetLocalCinUpdateTestSettings(nativeSettings);
    g_moduleInstance = GetModuleHandleW(nullptr);
    Application::EnableVisualStyles();
    Application::SetCompatibleTextRenderingDefault(false);
    Application::Run(gcnew LocalCinUpdateForm());
    return 0;
}

#pragma managed(push, off)
int main()
{
    return StartCininputOnSta(RunUiTest);
}
#pragma managed(pop)
