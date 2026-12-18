#pragma once
#define INK_TEST_APP
#include "../src/app_shortcuts.cpp"
#include "../src/app_agent.cpp"
#include "../src/app_writer.cpp"
// Compile the actual application implementations in one test translation unit.
// This lets each suite substitute Win32 dialogs, clipboard and failure probes.
#include "../src/app_window.cpp"
#include "../src/app_tutorial.cpp"
#include "../src/app_documents.cpp"
#include "../src/app_classroom.cpp"
#include "../src/app_edits.cpp"
#include "../src/app_tools.cpp"
#include "../src/app_pages.cpp"
#include "../src/app_export.cpp"
#include "../src/app_input.cpp"
#include "../src/app_messages.cpp"
