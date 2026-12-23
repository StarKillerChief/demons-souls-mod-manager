# SPDX-License-Identifier: MIT
# The Microsoft WebView2 SDK (headers and the static loader), used by the Nexus download window. The package lives
# OUTSIDE this repository (DESMM_WEBVIEW2_DIR); configure refuses a file whose SHA-256 is not the pinned one.
#
#   curl -L -o <DESMM_WEBVIEW2_DIR>/microsoft.web.webview2.1.0.4402.50.nupkg \
#        https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/1.0.4402.50
#
# The WebView2 RUNTIME is not part of it and is never bundled or installed: the player's Windows has it or does not.
set(DESMM_PIN_WEBVIEW2_VERSION "1.0.4402.50")
set(DESMM_PIN_WEBVIEW2_FILE    "microsoft.web.webview2.1.0.4402.50.nupkg")
set(DESMM_PIN_WEBVIEW2_SHA256  "ce932a5fc2e49a050839434eec3d31f8ff0b7cb8e2ffcc79cb541b256f4b1f2b")
