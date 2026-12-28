next_part(menu menu.cpp window.cpp reader.cpp ui.cpp draw.cpp surface.cpp view.cpp model.cpp edit.cpp sheet.cpp disk.cpp text.cpp
  USES next_lang next_show d2d1 dwrite windowscodecs dwmapi imm32 uiautomationcore ole32 oleaut32 user32 gdi32 delayimp)
# Loaded only when the menus first open. 4199: programs without menus have nothing to delay.
target_link_options(next_menu INTERFACE /IGNORE:4199 /DELAYLOAD:d2d1.dll /DELAYLOAD:dwrite.dll /DELAYLOAD:dwmapi.dll /DELAYLOAD:imm32.dll /DELAYLOAD:uiautomationcore.dll)

# The tests, pictures of every page (`next_menu_tests shots FOLDER`), and the menus with a made-up player to try (`demo`, `demo remote`).
add_executable(next_menu_tests tests.cpp fake.cpp shots.cpp)
target_link_libraries(next_menu_tests PRIVATE next_menu)
add_test(NAME menu COMMAND next_menu_tests)
