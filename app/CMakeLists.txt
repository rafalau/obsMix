cmake_minimum_required(VERSION 3.28...3.30)

# obsMix: live production switcher built on libobs.
# Built as part of the OBS tree (see ../obs-studio/CMakeLists.txt) so it shares libobs,
# the plugins and the rundir layout.

# CorePrivate: QZipReader, to read .gtzip titles (Qt is pinned by obs-deps).
# Before Qt 6.9 (Debian 13 has 6.8) the private target comes with Core and is not a separate component.
find_package(Qt6 REQUIRED Widgets Svg Network)
if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
  find_package(Qt6 REQUIRED CorePrivate)
endif()
find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swscale)
find_package(LibDataChannel 0.20 REQUIRED)

add_executable(obsmix WIN32)

target_sources(
  obsmix
  PRIVATE
    src/main.cpp
    src/PluginApi.hpp
    src/Plugins.cpp
    src/PluginShortcuts.cpp
    src/PluginShortcuts.hpp
    src/ShortcutTriggerCard.hpp
    src/Plugins.hpp
    src/AudioDialogs.cpp
    src/AudioDialogs.hpp
    src/AudioEngine.cpp
    src/DefaultAudioDevice.cpp
    src/AudioEngine.hpp
    src/DefaultAudioDevice.hpp
    src/Engine.cpp
    src/Engine.hpp
    src/ChromaKey.hpp
    src/ShaderTransitions.hpp
    src/TransitionEffects.hpp
    src/EngineList.cpp
    src/EngineListTransition.cpp
    src/ListFader.cpp
    src/ListTransitionDialog.cpp
    src/ListTransitionDialog.hpp
    src/ListFader.hpp
    src/Stinger.cpp
    src/Stinger.hpp
    src/EnginePhotos.cpp
    src/EngineRaffle.cpp
    src/EngineNetwork.cpp
    src/EngineLink.cpp
    src/Link.cpp
    src/SrtStatsWindow.cpp
    src/Updater.cpp
    src/SupportWindow.cpp
    src/SupportWindow.hpp
    src/UpdateWindow.cpp
    src/AddInputLink.cpp
    src/InputSettingsLink.cpp
    src/SrtOutput.cpp
    src/RtspOutput.cpp
    src/InputTriggers.cpp
    src/FunctionPicker.cpp
    src/FunctionPicker.hpp
    src/InputTriggers.hpp
    src/InputSettingsTriggers.cpp
    src/RtspOutput.hpp
    src/RtspServer.cpp
    src/RtspServer.hpp
    src/SrtSender.cpp
    src/SrtSender.hpp
    src/SrtOutput.hpp
    src/NetSender.cpp
    src/NetSender.hpp
    src/NetClock.hpp
    src/Onvif.hpp
    src/NdiRuntime.hpp
    src/Omt.cpp
    src/MissingFiles.cpp
    src/MissingFiles.hpp
    src/RtspSource.cpp
    src/CameraModes.cpp
    src/CameraModes.hpp
    src/CameraControls.cpp
    src/CameraControls.hpp
    src/InputSettingsCamera.cpp
    src/UiWatchdog.cpp
    src/LinuxWindows.cpp
    src/LinuxWindows.hpp
    src/UiWatchdog.hpp
    src/SrtLink.cpp
    src/SrtLink.hpp
    src/SrtInput.hpp
    src/RtspSource.hpp
    src/Omt.hpp
    src/NetOutputs.hpp
    src/Multiview.cpp
    src/Multiview.hpp
    src/AddInputStream.cpp
    src/AddInputRtsp.cpp
    src/AddInputPtz.cpp
    src/AddInputDesktop.cpp
    src/Onvif.cpp
    src/AddInputAudio.cpp
    src/EngineAudioInput.cpp
    src/SettingsApi.cpp
    src/SettingsOutputs.cpp
    src/EngineMedia.cpp
    src/EngineSpeed.cpp
    src/EngineTransitions.cpp
    src/EngineOutputs.cpp
    src/EngineDecodeSize.cpp
    src/EngineClip.cpp
    src/EngineStreamHealth.cpp
    src/EngineExternal.cpp
    src/EngineDevices.cpp
    src/SystemMute.cpp
    src/SystemMute.hpp
    src/FrameWindow.cpp
    src/FrameWindow.hpp
    src/EngineSnapshot.cpp
    src/PerformanceWindow.cpp
    src/EngineProject.cpp
    src/EngineAdd.cpp
    src/EngineData.cpp
    src/EngineLayers.cpp
    src/EngineAssets.cpp
    src/EngineColour.cpp
    src/ChromaKey.cpp
    src/ShaderTransitions.cpp
    src/TransitionEffects.cpp
    src/EngineTitleTime.cpp
    src/InputSettingsColour.cpp
    src/InputSettingsWidgets.hpp
    src/EngineWipe.cpp
    src/EngineListSync.cpp
    src/WipeDeckWindow.cpp
    src/WipeDeckWindow.hpp
    src/SelfTestWipe.cpp
    src/SelfTestNdi.cpp
    src/SelfTestNetClock.cpp
    src/SelfTestDecodeSize.cpp
    src/SelfTestListSync.cpp
    src/AssetsWindow.cpp
    src/AssetsWindow.hpp
    src/OpenPresetDialog.cpp
    src/OpenPresetDialog.hpp
    src/PhotosWindow.cpp
    src/PhotosWindow.hpp
    src/Raffle.cpp
    src/Raffle.hpp
    src/CaptionSource.cpp
    src/CaptionSource.hpp
    src/RaffleSource.cpp
    src/RaffleSource.hpp
    src/RafflePictures.cpp
    src/RafflePictures.hpp
    src/RaffleWheel.cpp
    src/RaffleWheel.hpp
    src/RaffleWindow.cpp
    src/RaffleWindow.hpp
    src/SystemStats.cpp
    src/SystemStats.hpp
    src/Version.hpp
    src/Link.hpp
    src/SrtStatsWindow.hpp
    src/Updater.hpp
    src/UpdateWindow.hpp
    src/PerformanceWindow.hpp
    src/VideoProxy.cpp
    src/VideoProxy.hpp
    src/DataSource.cpp
    src/DataSource.hpp
    src/PageDialog.cpp
    src/PageDialog.hpp
    src/SettingsDialog.cpp
    src/SettingsDialog.hpp
    src/InputSettingsDialog.cpp
    src/InputSettingsPosition.cpp
    src/InputSettingsDialog.hpp
    src/AddInputDialog.cpp
    src/AddInputTitle.cpp
    src/AddInputRaffle.cpp
    src/ApiFunctions.cpp
    src/ApiFunctions.hpp
    src/ApiServer.cpp
    src/ApiServer.hpp
    src/AddInputDialog.hpp
    src/BrowserInteract.cpp
    src/BrowserInteract.hpp
    src/ProjectStore.cpp
    src/ProjectStore.hpp
    src/Equalizer.cpp
    src/Equalizer.hpp
    src/Gpu.cpp
    src/Gpu.hpp
    src/Icons.cpp
    src/Icons.hpp
    src/Widgets.cpp
    src/Toast.cpp
    src/SplitterMemory.cpp
    src/SingleInstance.cpp
    src/ShutdownWatchdog.cpp
    src/Widgets.hpp
    src/Toast.hpp
    src/SplitterMemory.hpp
    src/SingleInstance.hpp
    src/ShutdownWatchdog.hpp
    src/FlowLayout.cpp
    src/FlowLayout.hpp
    src/ObsDisplay.cpp
    src/ObsDisplay.hpp
    src/MainWindow.cpp
    src/MainWindow.hpp
    src/MainWindowInputs.cpp
    src/MainWindowMonitorBar.cpp
    src/MainWindowProgramView.cpp
    src/MainWindowStreamSettings.cpp
    src/MainWindowOutputs.cpp
    src/MainWindowExternal.cpp
    src/MainWindowPreset.cpp
    src/InputTile.cpp
    src/InputTile.hpp
    src/ListPanel.cpp
    src/ListPanel.hpp
    src/MediaProbe.cpp
    src/VideoFrames.cpp
    src/VideoFrames.hpp
    src/StingerDialog.cpp
    src/StingerDialog.hpp
    src/MediaProbe.hpp
    src/Ndi.cpp
    src/NdiLoad.cpp
    src/NdiLoad.hpp
    src/Ndi.hpp
    src/SelfTest.cpp
    src/SelfTest.hpp
    src/StillImage.cpp
    src/SlidesWeb.cpp
    src/SlidesConverter.cpp
    src/EngineSlides.cpp
    src/VideoEncoders.cpp
    src/StillImage.hpp
    src/SlidesWeb.hpp
    src/SlidesConverter.hpp
    src/VideoEncoders.hpp
    src/Title.cpp
    src/Title.hpp
    src/TitleFile.cpp
    src/TitleTicker.cpp
    src/TitleConvert.cpp
    src/TitlePsd.cpp
    src/TitlePsd.hpp
    src/TitlePsdEffects.cpp
    src/TitleDesigner.cpp
    src/TitleDesignerSelection.cpp
    src/IconsDesigner.cpp
    src/TitleCanvas.cpp
    src/TitleCanvasGuides.cpp
    src/TitleDesignerPanels.cpp
    src/TitlePropertiesTicker.cpp
    src/TitleOptionsBar.cpp
    src/FontStyleBox.cpp
    src/Shortcuts.cpp
    src/LayerLayouts.cpp
    src/LevelMeter.cpp
    src/ShortcutsWindow.cpp
    src/ShortcutActions.cpp
    src/ShortcutEditor.cpp
    src/ShortcutsLook.cpp
    src/DeckPictures.cpp
    src/DeckPictures.hpp
    src/Midi.cpp
    src/SelfTestFormats.cpp
    src/SelfTestShortcuts.cpp
    src/Placeholder.cpp
    src/Placeholder.hpp
    src/PortraitSource.cpp
    src/CleanFeed.cpp
    src/AppWindow.cpp
    src/OutputInput.cpp
    src/NumberText.cpp
    src/NumberText.hpp
    src/Scripts.cpp
    src/Scripts.hpp
    src/ScriptRun.cpp
    src/ScriptRun.hpp
    src/ScriptComplete.cpp
    src/ScriptComplete.hpp
    src/ScriptEditor.cpp
    src/ScriptEditor.hpp
    src/ScriptsPanel.cpp
    src/ScriptsPanel.hpp
    src/SelfTestScripts.cpp
    src/SelfTestOutput.cpp
    src/SelfTestLink.cpp
    src/SelfTestWindows.cpp
    src/Ptz.cpp
    src/PtzManager.cpp
    src/PtzView.cpp
    src/PtzBridge.cpp
    src/PtzBridge.hpp
    src/PtzBridgeRelay.cpp
    src/PtzBridgeRelay.hpp
    src/PtzBridgeScan.cpp
    src/PtzBridgeScan.hpp
    src/SettingsPtzBridge.cpp
    src/SelfTestPtzBridge.cpp
    src/PtzPositions.cpp
    src/SafeAreas.cpp
    src/Scopes.cpp
    src/Scopes.hpp
    src/SafeAreas.hpp
    src/PtzPositions.hpp
    src/PtzPicture.cpp
    src/InputSettingsPtzPicture.cpp
    src/MonitorPtz.cpp
    src/SelfTestPtz.cpp
    src/SelfTestCamera.cpp
    src/SelfTestRtsp.cpp
    src/SelfTestRaffle.cpp
    src/SelfTestSlides.cpp
    src/SelfTestCaption.cpp
    src/SelfTestTransitions.cpp
    src/SelfTestListTransition.cpp
    src/SelfTestAudioBuffer.cpp
    src/SelfTestAssets.cpp
    src/Ptz.hpp
    src/PtzManager.hpp
    src/PtzView.hpp
    src/PtzPicture.hpp
    src/MonitorPtz.hpp
    src/InputSettingsPtz.cpp
    src/PortraitSource.hpp
    src/CleanFeed.hpp
    src/AppWindow.hpp
    src/OutputInput.hpp
    src/TitleAnim.cpp
    src/TitleAnim.hpp
    src/TitleSource.cpp
    src/TitleSource.hpp
    src/TitleEditor.cpp
    src/DataBindingDialog.cpp
    src/DataBindingDialog.hpp
    src/DataSourcesWindow.cpp
    src/DataSourcesWindow.hpp
    src/TitleEditor.hpp
    src/TitleDesigner.hpp
    src/TitleCanvas.hpp
    src/TitleDesignerPanels.hpp
    src/TitleOptionsBar.hpp
    src/FontStyleBox.hpp
    src/Shortcuts.hpp
    src/LayerLayouts.hpp
    src/LevelMeter.hpp
    src/ShortcutsWindow.hpp
    src/ShortcutActions.hpp
    src/ShortcutEditor.hpp
    src/ShortcutsLook.hpp
    src/Midi.hpp
    third_party/qrcodegen/qrcodegen.cpp
    third_party/rtmidi/RtMidi.cpp
    third_party/quickjs/quickjs-amalgam.c
    src/AudioMixer.cpp
    src/BigPreview.cpp
    src/VideoCall.cpp
    src/VideoCallMedia.cpp
    src/VideoCallRtp.cpp
    src/VideoCallRtp.hpp
    src/VideoCallStats.cpp
    src/CallStatsPanel.cpp
    src/CallStatsPanel.hpp
    src/EngineCall.cpp
    src/CallManager.cpp
    src/CallCameraPanel.cpp
    src/CallManager.hpp
    src/CallCameraPanel.hpp
    src/MainWindowCall.cpp
    src/VideoCallInternal.hpp
    src/CallReturn.cpp
    src/CallReturn.hpp
    src/AudioTap.hpp
    src/AddInputCall.cpp
    src/SelfTestCall.cpp
    src/SelfTestInputs.cpp
    src/SelfTestListSwitch.cpp
    src/SelfTestListMotion.cpp
    src/SelfTestListFreeze.cpp
    src/SelfTestTitle.cpp
    src/VideoCall.hpp
    src/AudioMixer.hpp
    src/BigPreview.hpp
    src/Language.cpp
    src/Language.hpp
    src/SplashScreen.cpp
    src/SplashScreen.hpp
    src/Theme.hpp
    resources/obsmix.qrc
)

# Executable icon. obsmix.ico is generated from resources/obsmix-logo.svg by
# "obsmix.exe --write-icon <path>", so the very first build runs without it.
if(OS_WINDOWS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/obsmix.ico")
  target_sources(obsmix PRIVATE resources/obsmix.rc)
endif()

set_target_properties(obsmix PROPERTIES AUTOMOC ON AUTOUIC OFF AUTORCC ON)

# NDI SDK headers only: the NDI runtime is loaded at run time (src/Ndi.cpp).
target_include_directories(obsmix PRIVATE third_party/ndi third_party/omt third_party/qrcodegen third_party/rtmidi third_party/quickjs)

# MIDI controllers (RtMidi, MIT; docs/27): WinMM on Windows, ALSA on Linux, CoreMIDI on macOS. Third-party
# code: built without obsMix's warning level.
if(WIN32)
  target_compile_definitions(obsmix PRIVATE __WINDOWS_MM__)
  target_link_libraries(obsmix PRIVATE winmm)
elseif(APPLE)
  target_compile_definitions(obsmix PRIVATE __MACOSX_CORE__)
  target_link_libraries(obsmix PRIVATE "-framework CoreMIDI" "-framework CoreAudio" "-framework CoreFoundation")
else()
  find_package(ALSA REQUIRED)
  target_compile_definitions(obsmix PRIVATE __LINUX_ALSA__)
  target_link_libraries(obsmix PRIVATE ALSA::ALSA)
endif()
if(MSVC)
  set_source_files_properties(third_party/rtmidi/RtMidi.cpp PROPERTIES COMPILE_OPTIONS "/W0;/WX-")
  # QuickJS (MIT; scripts, docs/40) is C11 with atomics.
  set_source_files_properties(third_party/quickjs/quickjs-amalgam.c PROPERTIES COMPILE_OPTIONS "/W0;/WX-;/std:c11;/experimental:c11atomics")
else()
  set_source_files_properties(third_party/rtmidi/RtMidi.cpp PROPERTIES COMPILE_OPTIONS "-w")
  set_source_files_properties(third_party/quickjs/quickjs-amalgam.c PROPERTIES COMPILE_OPTIONS "-w;-D_GNU_SOURCE")
endif()

target_link_libraries(obsmix PRIVATE OBS::libobs Qt6::Widgets Qt6::Svg Qt6::Network Qt6::CorePrivate FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale
                                     LibDataChannel::LibDataChannel)

# Example titles (own designs, JSON) next to the program: Add Input > Title > Examples.
add_custom_command(
  TARGET obsmix
  POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/titles"
          "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/titles"
  VERBATIM)
# Linux runs the installed tree (scripts/linux-build.sh): the titles go next to the program there too.
if(OS_LINUX)
  target_link_libraries(obsmix PRIVATE xcb) # LinuxWindows.cpp: window properties over XWayland / X11
  target_link_libraries(obsmix PRIVATE xcb-shm) # FrameWindow.cpp: the Fullscreen without GL (X11, PRIME)
  target_link_libraries(obsmix PRIVATE pulse) # SystemMute.cpp: a sound input muted in the system
  install(DIRECTORY titles DESTINATION "${OBS_EXECUTABLE_DESTINATION}" COMPONENT Runtime)
endif()

if(OS_WINDOWS)
  target_link_libraries(obsmix PRIVATE dxgi pdh psapi shell32 ws2_32)
  # Open Media Transport (MIT): libomt + its codec libvmx next to obsmix.exe, loaded at run time (docs/22).
  add_custom_command(
    TARGET obsmix
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/third_party/omt/win-x64/libomt.dll"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/omt/win-x64/libvmx.dll"
            "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/"
    VERBATIM)
  # Data sources at https:// addresses need Qt's TLS backend (Windows SChannel); OBS's helpers only
  # copy the plugins of Qt Core/Gui, so copy this one next to obsmix.exe.
  if(TARGET Qt6::QSchannelBackendPlugin)
    add_custom_command(
      TARGET obsmix
      POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/tls"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:Qt6::QSchannelBackendPlugin>"
              "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/tls/"
      VERBATIM)
  endif()
endif()

# The example titles go next to the program when installed too (cmake --install).
install(DIRECTORY titles DESTINATION "${OBS_EXECUTABLE_DESTINATION}")

set_target_properties_obs(obsmix PROPERTIES FOLDER "obsMix" OUTPUT_NAME obsmix)
include(controller/controller.cmake)
include(plugins/gado/gado.cmake)
