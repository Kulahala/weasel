#include <WeaselUpdateToastIdentity.h>
#include <WeaselUpdateToastIdentityCommand.h>

#include <notificationactivationcallback.h>

#include <iostream>
#include <string_view>

int wmain(int argc, wchar_t* argv[]) {
  if (argc != 2)
    return 2;
  const std::wstring_view arg = argv[1];
  if (IsUpdateToastIdentityCommand(arg))
    return RunUpdateToastIdentityCommand(arg);
  if (arg != L"/verify-update-com-offline")
    return 2;

  const HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(initialized))
    return 3;
  Microsoft::WRL::ComPtr<INotificationActivationCallback> activator;
  using namespace weasel::update_toast::sender;
  const HRESULT created =
      CoCreateInstance(kActivator, nullptr, CLSCTX_LOCAL_SERVER,
                       IID_PPV_ARGS(activator.GetAddressOf()));
  HRESULT callback = E_FAIL;
  if (SUCCEEDED(created)) {
    // An invalid token proves that the registered COM server handled the
    // request without allowing this smoke test to open a real browser.
    callback = activator->Activate(kAppId, L"invalid-test-token", nullptr, 0);
  }
  activator.Reset();
  CoUninitialize();
  std::cout << "COM create=0x" << std::hex << created << " callback=0x"
            << callback << '\n';
  return SUCCEEDED(created) && callback == E_INVALIDARG ? 0 : 1;
}
