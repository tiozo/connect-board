#pragma once

#include <QString>

// One link carries everything a friend needs to join: https://server/join#CODE. Browsers never
// send the part after # to the server, so the code stays out of its logs.
struct InviteLink {
    // Empty when the text held only a code.
    QString server;
    QString code;

    // Finds an invite link anywhere in the text, so a whole chat message can be pasted.
    static InviteLink read(const QString& text);
    QString toString() const;
    // A PNG data URL with the QR code of the link.
    QString qrCode() const;
};
