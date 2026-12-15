#include "PluginEditor.h"
#include <iostream>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    std::cout << "Starting processor" << std::endl;
    auto proc = std::make_unique<GranulumProcessor>();
    auto files = proc->listPresets();
    std::cout << "Installed " << files.size() << " files" << std::endl;
    for (const auto& file : files)
    {
        std::cout << file.getFullPathName() << std::endl;
        if (! proc->loadPreset(file) || proc->getPresetName() != file.getFileNameWithoutExtension())
            return 2;
    }
    return files.size() == 38 ? 0 : 3;
}
