Name:           luntib-web
Version:        1.12.18
Release:        1%{?dist}
Summary:        Browser-based offline lunar & Tibetan calendar
BuildArch:      noarch

License:        MIT
URL:            https://github.com/Ramble-sudo/luntib
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz

# 与桌面版共用同一 tag；浏览器版只需 xdg-utils
Requires:       xdg-utils
Recommends:     firefox
Recommends:     chromium

%description
luntib 网页版 is the browser edition of 藏汉双历: a fully offline HTML/CSS/JS
calendar overlaying Gregorian, Chinese lunar and Tibetan dates with festivals
and reminders. Launched via xdg-open in the default browser.

%prep
%autosetup -n luntib-%{version}

%build
# 纯静态站点，无需编译

%install
cd luntib-web
install -d %{buildroot}/usr/share/luntib-web
cp -r index.html js vendor assets %{buildroot}/usr/share/luntib-web/
install -Dm755 pack/luntib-web %{buildroot}/usr/bin/luntib-web
install -Dm644 pack/luntib-web.desktop %{buildroot}/usr/share/applications/luntib-web.desktop
install -Dm644 pack/luntib-web.svg %{buildroot}/usr/share/icons/hicolor/scalable/apps/luntib-web.svg

%files
%license luntib-web/vendor/lunar-LICENSE.txt
/usr/bin/luntib-web
/usr/share/applications/luntib-web.desktop
/usr/share/icons/hicolor/scalable/apps/luntib-web.svg
/usr/share/luntib-web/

%changelog
* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.18-1
- 同步新增公历节日与假期规则（18 条）及公历节日分组与配色，版本跟随桌面版。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.17-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.16-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.15-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Jan 02 2027 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.14-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Thu Dec 31 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.13-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.12-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.11-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.10-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 30 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.9-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.8-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.7-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Mon Dec 28 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.6-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.5-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.4-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.3-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.2-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sun Dec 27 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.1-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.12.0-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.8-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.7-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.6-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Sat Dec 26 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.5-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Fri Dec 25 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.11.4-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.10.0-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.9.0-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Thu Dec 24 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.8.0-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.4-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.3-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.2-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.1-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.7.0-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Wed Dec 23 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.6.1-1
- 跟随桌面版同步版本号，网页版功能无改动。

* Tue Dec 22 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.6.1-1
- 网页版同步：新增内置节日（二十四节气、汉传斋日/佛教节日、藏传殊胜日）、
  自定义节日生日/纪念日类型与小图标、节日分组/搜索与弱化显示。

* Mon Dec 21 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.5.1-1
- 跟随桌面版同步版本号，无网页功能改动。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.5.0-1
- 跟随桌面版同步版本号，无网页功能改动。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.4.0-1
- 跟随桌面版同步版本号，无网页功能改动。

* Sun Dec 20 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.3.1-1
- 跟随桌面版同步版本号，无网页功能改动。

* Sat Dec 19 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.3.0-1
- 跟随桌面版同步版本号，无网页功能改动。

* Fri Dec 18 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.2.1-1
- 跟随桌面版同步版本号，无网页功能改动。

* Thu Dec 17 2026 Ramble-sudo <Ramble-sudo@users.noreply.github.com> - 1.2.0-1
- 网页版更名 luntib-web，与桌面版 luntib 同时发布。
