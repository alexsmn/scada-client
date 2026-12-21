#pragma once

#include <filesystem>
#include <functional>
#include <memory>

class DisplayWidget;
class QWidget;
class SelectionPanel;
class SelectionPanelRegistry;

// Contributes the Inspector's Faceplate section (backlog 1205): the faceplate
// drawn for the selected object's type, pointed at that object and live.
// Shown only while the selection is a single object whose type has a
// faceplate in the public files' Faceplates folder, and the display runtime
// can re-point one (display ABI 5).
void RegisterFaceplateSelectionPanel(SelectionPanelRegistry& registry);

// The panel itself, over `faceplates_dir`, which is asked on every selection
// change so files the Server publishes later are found. Exposed for tests.
std::unique_ptr<SelectionPanel> MakeFaceplateSelectionPanel(
    std::function<std::filesystem::path()> faceplates_dir);

// A new frame holding `display` as the Faceplate section draws it: the
// page's proportions, at most a dozen lines wide, centred, with no page
// background. The frame owns
// `display`. Exposed for the screenshot generator.
QWidget* MakeFaceplateFrame(DisplayWidget* display);
