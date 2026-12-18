#include "welcome_page.h"

#include <QCryptographicHash>

namespace {

const QByteArray kStyle = R"(
body{margin:0;background:#f8f5ec;color:#233c37;font:17px/1.5 system-ui,sans-serif}
main{max-width:26rem;margin:0 auto;padding:3rem 1.25rem}
h1{font-size:2rem;line-height:1.2;margin:0 0 1rem}
li{margin:.5rem 0}
input{box-sizing:border-box;width:100%;padding:.75rem;border:1px solid #d9d4c6;border-radius:12px;background:#fff;color:inherit;font:inherit}
button{margin-top:.75rem;padding:.75rem 1.25rem;border:0;border-radius:12px;background:#233c37;color:#f8f5ec;font:inherit}
.small{color:#516962;font-size:.95rem}
)";

const QByteArray kScript = R"(
const invited = /^#[A-Za-z0-9_-]+$/.test(location.hash);
document.getElementById("invite").hidden = !invited;
document.getElementById("broken").hidden = invited;
const link = document.getElementById("link");
const copy = document.getElementById("copy");
link.value = location.href;
copy.addEventListener("click", async () => {
  link.select();
  try { await navigator.clipboard.writeText(link.value); } catch { document.execCommand("copy"); }
  copy.textContent = "Copied";
});
)";

const QByteArray kPage = R"(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="robots" content="noindex">
<meta property="og:title" content="Join me on Connect Board">
<meta property="og:description" content="Notes and pictures between friends, gone after 24 hours.">
<title>Connect Board invite</title>
<style>@STYLE@</style>
</head>
<body>
<main>
<h1>You're invited to Connect Board</h1>
<p>Notes and pictures between friends, gone after 24 hours.</p>
<div id="invite" hidden>
<ol>
<li>Get the app from the friend who invited you.</li>
<li>Copy this link and paste it into the app.</li>
<li>Pick a nickname and join.</li>
</ol>
<input id="link" readonly aria-label="Invite link">
<button id="copy" type="button">Copy link</button>
<p class="small">It works once, within 24 hours. Only share it with the person it's for.</p>
</div>
<p id="broken">This link is missing its invite code. Ask your friend to send the whole link again.</p>
</main>
<script>@SCRIPT@</script>
</body>
</html>
)";

// Lets the browser run only these exact texts.
QByteArray allowed(const QByteArray& text) {
    return "'sha256-" + QCryptographicHash::hash(text, QCryptographicHash::Sha256).toBase64() + "'";
}

}

QString inviteLink(const QString& serverUrl, const QString& code) {
    return serverUrl + QStringLiteral("/join#") + code;
}

ApiResult welcomePage() {
    static const QByteArray page = QByteArray(kPage).replace("@STYLE@", kStyle).replace("@SCRIPT@", kScript);
    static const QByteArray policy = "default-src 'none'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'; style-src "
        + allowed(kStyle) + "; script-src " + allowed(kScript);
    ApiResult result = binaryResult(200, QByteArrayLiteral("text/html; charset=utf-8"), page);
    result.headers = {
        {QByteArrayLiteral("Content-Security-Policy"), policy},
        {QByteArrayLiteral("Referrer-Policy"), QByteArrayLiteral("no-referrer")},
        {QByteArrayLiteral("X-Content-Type-Options"), QByteArrayLiteral("nosniff")},
        {QByteArrayLiteral("Cache-Control"), QByteArrayLiteral("no-cache")}};
    return result;
}
