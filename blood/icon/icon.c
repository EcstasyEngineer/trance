/* The program's icon, as resource 1 of whatever links this: Explorer, the taskbar, the windows and the tray all look there.
   Blood's ld_flags take no .res file, but the linker takes one that an object file names, wherever it lies next to this one.
   After a change to trance.ico: `llvm-rc /FO trance.res trance.rc` in this folder. */
#pragma comment(linker, "\"/DEFAULTLIB:" __FILE__ "/../trance.res\"")
