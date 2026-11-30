#!/bin/bash
# Builds a realistic fake machine: seed-home.sh BASE [NAME] -> BASE/home (HOME) and BASE/sys (KARRY_SYSROOT)
set -e
base=$1; name=${2:-alpha}
here=$(cd "$(dirname "$0")" && pwd)
h=$base/home; s=$base/sys
c=$h/.config; d=$h/.local/share
mkdir -p "$c" "$d" "$s/etc" "$s/usr/bin" "$s/usr/share/plasma/plasmoids" "$s/usr/share/color-schemes"
printf '%s\n' "$(echo "$name-machine" | sha256sum | cut -c1-32)" > "$s/etc/machine-id"
printf 'NAME="Arch Linux"\nID=arch\n' > "$s/etc/os-release"
echo "host-$name" > "$s/etc/hostname"
cat > "$c/kdeglobals" <<'K'
[General]
ColorScheme=BreezeDark
Name[$i]=Breeze Dark
Font=Noto Sans,10,-1,5,400,0,0,0,0,0,0,0,0,0,0,1

[Icons]
Theme=breeze-dark

[KDE]
LookAndFeelPackage=org.kde.breezedark.desktop
widgetStyle=Breeze

[KScreen]
ScreenScaleFactors=eDP-1=1;

[KFileDialog Settings]
Show Bookmarks=true
K
printf '[Windows]\nBorderSnapZone=10\nFocusPolicy=ClickToFocus\n\n[Plugins]\nblurEnabled=true\nkwin4_effect_fadeEnabled=true\n\n[org.kde.kdecoration2]\ntheme=Breeze\n' > "$c/kwinrc"
cp "$here/../crates/karry-core/tests/fixtures/kglobalshortcutsrc" "$c/kglobalshortcutsrc"
printf '[Theme]\nname=breeze-dark\n' > "$c/plasmarc"
printf '[Mouse]\ncursorTheme=breeze_cursors\n\n[Keyboard]\nRepeatDelay=250\n' > "$c/kcminputrc"
printf '[General]\nBrightnessControl=true\n' > "$c/powermanagementprofilesrc"
printf '[Formats]\nLANG=ru_RU.UTF-8\nLC_TIME=de_DE.UTF-8\n' > "$c/plasma-localerc"
cat > "$c/plasma-org.kde.plasma.desktop-appletsrc" <<'K'
[Containments][1]
activityId=
formfactor=2
lastScreen=0
plugin=org.kde.panel

[Containments][1][Applets][2]
plugin=org.kde.plasma.kickoff

[Containments][1][Applets][3]
plugin=org.kde.plasma.taskmanager

[Containments][1][Applets][4]
plugin=org.kde.plasma.systemtray

[ScreenMapping]
itemsOnDisabledScreens=
K
printf '[General]\nColumns=3\n' > "$c/dolphinrc"
mkdir -p "$c/autostart" "$c/gtk-3.0" "$c/Kvantum"
printf '[Desktop Entry]\nType=Application\nName=Present\nExec=sh\n' > "$c/autostart/present.desktop"
printf '[Desktop Entry]\nType=Application\nName=Gone\nExec=notinstalledprog\n' > "$c/autostart/gone.desktop"
printf '[Settings]\ngtk-theme-name=Breeze\n' > "$c/gtk-3.0/settings.ini"
printf '[General]\ntheme=KvArc\n' > "$c/Kvantum/kvantum.kvconfig"
printf '#!/bin/sh\n' > "$s/usr/bin/sh"; chmod +x "$s/usr/bin/sh"
# secrets and machine files that must never leave this machine
mkdir -p "$d/kwalletd" "$c/kdeconnect" "$d/kscreen"
echo SECRETWALLET > "$d/kwalletd/kdewallet.kwl"; echo SECRETACCOUNT > "$c/libaccounts-glib"
echo SECRETPAIR > "$c/kdeconnect/privateKey.pem"; echo SECRETIO > "$c/kioslaverc"
echo '{"outputs":[]}' > "$c/kwinoutputconfig.json"; echo '{}' > "$d/kscreen/outputs"
# wallpapers and 150 user plugins of ~45 files each: about 7000 files
mkdir -p "$d/wallpapers" "$d/color-schemes" "$d/plasma/plasmoids" "$d/icons/MyIcons/16" "$d/kwin/scripts"
for i in $(seq 1 40); do head -c 2000 /dev/zero | tr '\0' x > "$d/wallpapers/wall$i.jpg"; done
printf '[General]\nName=Mine\n\n[Colors:Window]\nBackgroundNormal=1,2,3\n' > "$d/color-schemes/Mine.colors"
echo '<svg/>' > "$d/icons/MyIcons/16/a.svg"; printf '[Icon Theme]\nName=MyIcons\n' > "$d/icons/MyIcons/index.theme"
for i in $(seq 1 ${SEED_PLUGINS:-150}); do
  p=$d/plasma/plasmoids/org.example.widget$i
  mkdir -p "$p/contents/ui" "$p/contents/config" "$p/contents/locale"
  printf '{"KPlugin":{"Id":"org.example.widget%s","Name":"Widget %s","Version":"1.%s"}}\n' $i $i $i > "$p/metadata.json"
  for k in $(seq 1 14); do echo "import QtQuick // $i $k" > "$p/contents/ui/f$k.qml"; done
  for k in $(seq 1 14); do echo "<xml $k/>" > "$p/contents/config/c$k.xml"; done
  for k in $(seq 1 16); do echo "msgid \"a\"" > "$p/contents/locale/l$k.po"; done
done
for i in 1 2 3; do mkdir -p "$d/kwin/scripts/script$i/contents/code"; echo "{\"KPlugin\":{\"Id\":\"script$i\"}}" > "$d/kwin/scripts/script$i/metadata.json"; echo "// js" > "$d/kwin/scripts/script$i/contents/code/main.js"; done
printf '[General]\nName=BreezeDark\n' > "$s/usr/share/color-schemes/BreezeDark.colors"
