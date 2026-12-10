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
    controller/Receiver.cpp
    controller/Receiver.hpp
    controller/State.cpp
    controller/State.hpp
    controller/WidgetsLive.cpp
    controller/WidgetsReturn.cpp
    controller/WidgetsSync.cpp
    controller/WidgetsTitle.cpp
    src/FlowLayout.cpp
    src/NdiLoad.cpp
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
)

if(OS_WINDOWS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/obsmix.ico")
  target_sources(obsmix-controller PRIVATE resources/obsmix.rc)
endif()

set_target_properties(obsmix-controller PROPERTIES AUTOMOC ON AUTOUIC OFF AUTORCC ON)
# controller/obs-shim: blog() and os_gettime_ns() without libobs (no libobs DLLs to load or copy).
target_include_directories(obsmix-controller PRIVATE controller/obs-shim src third_party/ndi)
# The returns (docs/44): FFmpeg for SRT / RTSP (libsrt comes with FFmpeg's DLLs); the NDI runtime is loaded at run time.
find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale)
target_link_libraries(obsmix-controller PRIVATE Qt6::Widgets Qt6::Svg Qt6::Network FFmpeg::avformat FFmpeg::avcodec
                                                FFmpeg::avutil FFmpeg::swscale)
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
