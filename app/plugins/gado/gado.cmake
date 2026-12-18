# Cattle auction plugin (docs/48): built with obsMix, installed apart. It lands in obsmix-plugins/ next to
# obsmix.exe, which the obsMix installer leaves out; scripts/plugin-installer.ps1 makes its own installer.
add_library(obsmix-plugin-gado MODULE)
target_sources(
  obsmix-plugin-gado
  PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/GadoPlugin.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoPanel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoPanel.hpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoDialogs.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoDialogs.hpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoData.cpp
    ${CMAKE_CURRENT_LIST_DIR}/GadoData.hpp
    ${CMAKE_CURRENT_LIST_DIR}/gado.qrc
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PluginApi.hpp)
set_target_properties(obsmix-plugin-gado PROPERTIES AUTOMOC ON AUTORCC ON)
target_include_directories(obsmix-plugin-gado PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(obsmix-plugin-gado PRIVATE Qt6::Widgets)
set_target_properties(
  obsmix-plugin-gado
  PROPERTIES FOLDER "obsMix"
             PREFIX ""
             OUTPUT_NAME obsmix-plugin-gado
             RUNTIME_OUTPUT_DIRECTORY "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/obsmix-plugins"
             LIBRARY_OUTPUT_DIRECTORY "${OBS_OUTPUT_DIR}/$<CONFIG>/${OBS_EXECUTABLE_DESTINATION}/obsmix-plugins")
install(TARGETS obsmix-plugin-gado LIBRARY DESTINATION "${OBS_EXECUTABLE_DESTINATION}/obsmix-plugins" COMPONENT Plugins
                                   RUNTIME DESTINATION "${OBS_EXECUTABLE_DESTINATION}/obsmix-plugins" COMPONENT Plugins)
