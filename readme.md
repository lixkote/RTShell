<p align="left">
    <img src="https://raw.githubusercontent.com/lixkote/RTShell/refs/heads/main/logo.png">
</p>


# RTShell

## Features:
- Real port/reimplementation of Windows RT Start menu update, not a crappy WPF recreation like DirectStart was
- All Windows RT Update 3 features (Start menu, rounded user profile pictures, auto-colorization)

For all changes see: https://betawiki.net/wiki/Windows_8.1_build_9600.18009

## Requirements:
- Windows 8.1/Server 2012 R2 64-bit/32-bit
- KB3138602, KB3184143, KB4054519 updates installed
- Twinui.dll version 6.3.9600.18819 and explorer.exe version 6.3.9600.18460
- Newer versions of twinui.dll and authui.dll can work too (since RTShell 2.8), if yours dont, send them zipped in [issues](https://github.com/lixkote/RTShell/issues)

## Questions?
Join my projects [Discord Server](https://discord.gg/rMwqmtktxC).

## Building:
You'll need 
- vs2019 (community will do)
1. Clone the repo
2. Run build-64bit.cmd or build-32bit.cmd
3. Done

## Installation:
Download & run ``rtshell-setup.exe``, then follow the wizard.

### FAQ:

**Q: How does it differ from DirectStart?**
A: Its not a WPF-based recreation like DirectStart was, it is the real deal being made to run on 8.1, so less bugs than DirectStart, more features and behaves exactly like the Windows 10 Beta's Start Menu.

**Q: Does it support metro and live tiles now?**
A: YES. Its 1:1 exactly as functional as the real Windows RT Update 3 / Windows 10 Technical Preview start menu.

**Q: Will you add windowed metro apps/any other 10TP feature?**
A: Atleast for now, **no**. The scope of this project is to port Windows RT Update 3 to normal 8.1. Nothing more, nothing less.

## Credits:
- Reprety, Allieistyping, [Amrsatrio](https://github.com/Amrsatrio) for the original windhawk start menu port code the start menu module was based upon, and for help with other things :)
- Microsoft for Windows RT Update 3
