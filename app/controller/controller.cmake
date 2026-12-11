# obsMix Controller (docs/44; included from ../CMakeLists.txt so its paths start at app/): a separate program that drives obsMix through its HTTP API. Qt only
# (no libobs), so it also runs on a computer without obsMix. Shares the look (Theme, Icons, PageDialog).

add_executable(obsmix-controller WIN32)

target_sources(
  obsmix-controller
  PRIVATE
    controller/main.cpp
    controller/Canvas.cpp
    controller/Canvas.hpp
    controller/Connection.cpp
    controller/Connection.hpp
    controller/ControllerWindow.cpp
    controller/DeckServer.cpp
    controller/DeckServer.hpp
    controller/ControllerWindow.hpp
    controller/ControlWidget.cpp
    controller/ControlWidget.hpp
    controller/Controls.cpp
    controller/Controls.hpp
    controller/AudioOut.cpp
    controller/AudioOut.hpp
    controller/NetFinder.cpp
    controller/NetFinder.hpp
    controller/Receiver.cpp
    controller/Receiver.hpp
    controller/ShortcutHostController.cpp
    controller/ShortcutHostController.hpp
    controller/State.cpp
    controller/State.hpp
    controller/WidgetsLive.cpp
    controller/WidgetsReturn.cpp
    controller/WidgetsSync.cpp
    controller/WidgetsTitle.cpp
    src/FlowLayout.cpp
    src/FunctionPicker.cpp
    src/FunctionPicker.hpp
    src/Midi.cpp
    src/Midi.hpp
    src/ShortcutActions.cpp
    src/ShortcutActions.hpp
    src/ShortcutEditor.cpp
    src/ShortcutEditor.hpp
    src/ShortcutHost.cpp
    src/ShortcutHost.hpp
    src/Shortcuts.cpp
    src/Shortcuts.hpp
    src/ShortcutsLook.cpp
    src/ShortcutsLook.hpp
    src/ShortcutsWindow.cpp
    src/ShortcutsWindow.hpp
    third_party/rtmidi/RtMidi.cpp
    src/NdiLoad.cpp
    src/Onvif.cpp
    src/Onvif.hpp
    src/NdiLoad.hpp
    src/SrtLink.cpp
    src/SrtLink.hpp
    src/FlowLayout.hpp
    src/Icons.cpp
    src/Icons.hpp
    src/IconsDesigner.cpp
    src/PageDialog.cpp
    src/PageDialog.hpp
    src/Widgets.cpp
    src/Widgets.hpp
    resources/obsmix.qrc
    controller/resources/controller.qrc
)

if(OS_WINDOWS)
  target_sources(obsmix-controller PRIVATE controller/resources/controller.rc)
endif()

set_target_properties(obsmix-controller PROPERTIES AUTOMOC ON AUTOUIC OFF AUTORCC ON)
# controller/obs-shim: blog() and os_gettime_ns() without libobs (no libobs DLLs to load or copy).
target_include_directories(obsmix-controller PRIVATE controller/obs-shim src third_party/ndi third_party/rtmidi)
# Shortcuts' MIDI controllers (RtMidi, as obsMix: docs/27).
# RtMidi.cpp's warning level is set where obsMix's is (../CMakeLists.txt, same directory).
if(WIN32)
  target_compile_definitions(obsmix-controller PRIVATE __WINDOWS_MM__)
  target_link_libraries(obsmix-controller PRIVATE winmm)
elseif(APPLE)
  target_compile_definitions(obsmix-controller PRIVATE __MACOSX_CORE__)
  target_link_libraries(obsmix-controller PRIVATE "-framework CoreMIDI" "-framework CoreAudio" "-framework CoreFoundation")
else()
  find_package(ALSA REQUIRED)
  target_compile_definitions(obsmix-controller PRIVATE __LINUX_ALSA__)
  target_link_libraries(obsmix-controller PRIVATE ALSA::ALSA)
endif()
# The returns (docs/44): FFmpeg for SRT / RTSP (libsrt comes with FFmpeg's DLLs); the NDI runtime is loaded at run time.
find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale swresample)
find_package(Qt6 REQUIRED COMPONENTS Multimedia)
target_link_libraries(obsmix-controller PRIVATE Qt6::Widgets Qt6::Svg Qt6::Network Qt6::Multimedia FFmpeg::avformat FFmpeg::avcodec
                                                FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample)
if(OS_WINDOWS)
  target_link_libraries(obsmix-controller PRIVATE ws2_32)
endif()

# Next to obsmix.exe (it uses the same Qt, FFmpeg and libobs DLLs), without OBS's helper: that one copies
# libobs' DLLs again, which fails while obsMix is open.
set_target_properties(
  obsmix-controller
  PROPERTIES FOLDER "obsMix"
             OUTPUT_NAME obsmix-controller
             RUNTIME_OUTPUT_DIRECTORY "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}")
install(TARGETS obsmix-controller RUNTIME DESTINATION "${OBS_EXECUTABLE_DESTINATION}" COMPONENT Runtime)

# The returns' sound (QAudioSink): Qt Multimedia and its Windows plugin next to the exe (obsMix itself does not use them).
if(OS_WINDOWS)
  add_custom_command(
    TARGET obsmix-controller
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Qt6::Multimedia>" "$<TARGET_FILE_DIR:obsmix-controller>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:obsmix-controller>/multimedia"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE_DIR:Qt6::Multimedia>/../plugins/multimedia/windowsmediaplugin.dll"
            "$<TARGET_FILE_DIR:obsmix-controller>/multimedia"
    VERBATIM)
endif()
