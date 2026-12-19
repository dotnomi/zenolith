// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/ui/DisplayProfile.h>

#include <zen/core/Metadata.h>
#include <zen/ui/Translate.h>

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QFile>
#include <QScreen>

#include <vector>

namespace zen::ui {

namespace {

const QString kService = QStringLiteral("org.freedesktop.ColorManager");
const QString kManagerPath = QStringLiteral("/org/freedesktop/ColorManager");
constexpr int kTimeoutMs = 400; // colord answers immediately; without colord do not wait long
constexpr qint64 kMaxProfileBytes = 8 * 1024 * 1024;

QVariant property(const QString& path, const QString& interface, const QString& name) {
    QDBusMessage call = QDBusMessage::createMethodCall(kService, path, QStringLiteral("org.freedesktop.DBus.Properties"),
                                                       QStringLiteral("Get"));
    call << interface << name;
    const QDBusMessage reply = QDBusConnection::systemBus().call(call, QDBus::Block, kTimeoutMs);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        return {};
    }
    return reply.arguments().constFirst().value<QDBusVariant>().variant();
}

/// Call a manager method directly (without QDBusInterface: its introspection creates a
/// meta-object cache that Qt never frees).
QDBusMessage managerCall(const QString& method, const QVariantList& arguments) {
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kManagerPath, kService, method);
    call.setArguments(arguments);
    return QDBusConnection::systemBus().call(call, QDBus::Block, kTimeoutMs);
}

QString deviceFor(const QString& outputName) {
    if (!QDBusConnection::systemBus().isConnected()) {
        return {};
    }
    if (!outputName.isEmpty()) {
        const QDBusReply<QDBusObjectPath> byName =
            managerCall(QStringLiteral("FindDeviceByProperty"), {QStringLiteral("XRANDR_name"), outputName});
        if (byName.isValid()) {
            return byName.value().path();
        }
    }
    // Only one display known (e.g. different output name under Wayland): take that one.
    const QDBusReply<QList<QDBusObjectPath>> displays =
        managerCall(QStringLiteral("GetDevicesByKind"), {QStringLiteral("display")});
    if (displays.isValid() && displays.value().size() == 1) {
        return displays.value().constFirst().path();
    }
    return {};
}

DisplayProfile fromFile(const QString& file) {
    DisplayProfile profile;
    profile.file = file;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxProfileBytes) {
        profile.problem = tx("Profile cannot be read");
        return profile;
    }
    const QByteArray icc = f.readAll();
    const std::vector<std::uint8_t> bytes(icc.cbegin(), icc.cend());
    profile.description = QString::fromStdString(core::iccDescription(bytes));
    if (profile.description.isEmpty()) {
        profile.description = file.section(u'/', -1);
    }
    const QColorSpace space = QColorSpace::fromIccProfile(icc);
    if (!space.isValid()) {
        profile.problem = tx("Profile type not supported (RGB matrix profiles only), shown as sRGB");
        return profile;
    }
    profile.space = space;
    return profile;
}

} // namespace

DisplayProfile displayProfileFor(const QScreen* screen) {
    if (const QString forced = qEnvironmentVariable("ZEN_DISPLAY_ICC"); !forced.isEmpty()) {
        return fromFile(forced);
    }
    const QString device = deviceFor(screen ? screen->name() : QString());
    if (device.isEmpty()) {
        return {};
    }
    const QVariant profiles = property(device, QStringLiteral("org.freedesktop.ColorManager.Device"),
                                       QStringLiteral("Profiles"));
    QList<QDBusObjectPath> paths;
    if (profiles.canConvert<QDBusArgument>()) {
        profiles.value<QDBusArgument>() >> paths;
    } else {
        paths = profiles.value<QList<QDBusObjectPath>>();
    }
    if (paths.isEmpty()) {
        return {};
    }
    // The first profile is the default profile of the device.
    const QString file = property(paths.constFirst().path(), QStringLiteral("org.freedesktop.ColorManager.Profile"),
                                  QStringLiteral("Filename"))
                             .toString();
    return file.isEmpty() ? DisplayProfile{} : fromFile(file);
}

DisplayProfileWatcher::DisplayProfileWatcher(QObject* parent) : QObject(parent) {
    QDBusConnection bus = QDBusConnection::systemBus();
    for (const QString& signal : {QStringLiteral("Changed"), QStringLiteral("DeviceChanged"),
                                  QStringLiteral("DeviceAdded"), QStringLiteral("DeviceRemoved")}) {
        bus.connect(kService, kManagerPath, kService, signal, this, SLOT(onColordChanged()));
    }
}

void DisplayProfileWatcher::onColordChanged() { emit changed(); }

} // namespace zen::ui
