# SPDX-FileCopyrightText: 2026 Project authors
# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.24)
project(files VERSION 0.1.0 LANGUAGES C CXX)
if(PROJECT_IS_TOP_LEVEL)
    set(PLATFORM_CASTI "services")
    include(cmake/parts.cmake)
    parts(platform design)
    enable_testing()
endif()

# SPDX-FileCopyrightText: 2026 Leven OS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
apps(files FilesApp
    FILES src/main.cpp src/folder.cpp src/folder.h src/work.cpp src/work.h src/spots.cpp src/spots.h src/previews.cpp src/previews.h src/conversions.h src/selection.cpp src/selection.h
    QML qml/Main.qml qml/ToolRow.qml qml/PathBar.qml qml/Sidebar.qml qml/Contents.qml qml/Line.qml qml/Tile.qml qml/Renaming.qml qml/ConflictDialog.qml qml/PreviewRibbon.qml qml/ArchivePassword.qml qml/Status.qml qml/SelectionBar.qml
    LIBRARIES services archive KF6::KIOGui KF6::Service KF6::JobWidgets KF6::WindowSystem)
