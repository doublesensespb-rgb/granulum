#include "PluginEditor.h"
#include <iostream>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    GranulumProcessor proc;
    auto files = proc.listPresets();
    if (files.size() != 38) return 1;
    for (const auto& file : files)
        if (! proc.loadPreset(file) || proc.getPresetName() != file.getFileNameWithoutExtension())
            return 2;
    std::cout << "38 presets passed" << std::endl;
    return 0;
}
