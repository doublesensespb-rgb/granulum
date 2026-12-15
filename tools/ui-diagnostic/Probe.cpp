#include "PluginEditor.h"
#include <iostream>
#include <stdexcept>

using namespace juce;

static void require(bool condition, const String& message)
{
    if (!condition)
        throw std::runtime_error(message.toStdString());
}

template <typename T, typename Predicate>
static T* findChild(Component& parent, const Predicate& matches)
{
    for (auto* child : parent.getChildren())
    {
        if (auto* item = dynamic_cast<T*>(child); item != nullptr && matches(*item))
            return item;
        if (auto* found = findChild<T>(*child, matches))
            return found;
    }
    return nullptr;
}

static void pump(int milliseconds = 70)
{
    MessageManager::getInstance()->runDispatchLoopUntil(milliseconds);
}

static MouseEvent mouse(Component& target, Point<float> point, int clicks)
{
    auto t = Time::getCurrentTime();
    return {Desktop::getInstance().getMainMouseSource(), point, ModifierKeys::leftButtonModifier,
            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &target, &target, t, point, t, clicks, false};
}

static Image save(Component& component, const File& out, const String& name, const ImageType& type)
{
    auto image = component.createComponentSnapshot(component.getLocalBounds(), true, 2.0f, type);
    FileOutputStream stream(out.getChildFile(name + ".png"));
    require(stream.openedOk() && PNGImageFormat().writeImageToStream(image, stream), "PNG " + name);
    return image;
}

static int brightPixels(const Image& image, Rectangle<int> region)
{
    int count = 0;
    for (int y = region.getY(); y < region.getBottom(); ++y)
        for (int x = region.getX(); x < region.getRight(); ++x)
        {
            const auto ink = image.getPixelAt(x, y);
            count += ink.getRed() > 145 && ink.getGreen() > 130 && ink.getBlue() > 110;
        }
    return count;
}

static int differences(const Image& before, const Image& after, Rectangle<int> region)
{
    int count = 0;
    for (int y = region.getY(); y < region.getBottom(); ++y)
        for (int x = region.getX(); x < region.getRight(); ++x)
            count += before.getPixelAt(x, y) != after.getPixelAt(x, y);
    return count;
}

static int failures = 0;
static void checkPaint(bool condition, const String& message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "PAINT FAILURE: " << message << std::endl;
    }
}

static void verifyLabel(const Image& img, const String& name, Rectangle<int> region)
{
    const int pixels = brightPixels(img, region);
    std::cout << name << " bright pixels in text area=" << pixels << std::endl;
    checkPaint(pixels > 25, "missing text pixels: " + name);
}

static Image saveWindow(Component& editor, const File& out, const String& name)
{
    auto* peer = editor.getPeer();
    require(peer != nullptr, "native peer");
    peer->performAnyPendingRepaintsNow();
    pump(180);
    const auto image = createSnapshotOfNativeWindow(peer->getNativeHandle());
    require(image.isValid(), "native window capture " + name);
    FileOutputStream stream(out.getChildFile(name + ".png"));
    require(stream.openedOk() && PNGImageFormat().writeImageToStream(image, stream), "window PNG " + name);
    return image;
}

static void sendMouse(Component& editor, Point<float> at, bool pressed)
{
    editor.getPeer()->handleMouseEvent(MouseInputSource::mouse, at,
                                       pressed ? ModifierKeys::leftButtonModifier : ModifierKeys::noModifiers,
                                       MouseInputSource::defaultPressure, MouseInputSource::defaultOrientation,
                                       Time::currentTimeMillis());
}

int main(int argc, char** argv)
{
    try
    {
        require(argc >= 3 && argc <= 5, "usage: Snapshot ABS_OUTPUT_DIR PRESET_STEM [--window] [--literal-colours]");
        bool realWindow = false, literalColours = false;
        for (int i = 3; i < argc; ++i)
        {
            const String flag(argv[i]);
            if (flag == "--bank-only") { ScopedJuceInitialiser_GUI gui; GranulumProcessor processor; return processor.listPresets().size() == 38 ? 0 : 1; }
            require(flag == "--window" || flag == "--literal-colours", "unknown option " + flag);
            realWindow |= flag == "--window";
            literalColours |= flag == "--literal-colours";
        }
        ScopedJuceInitialiser_GUI gui;
        auto printColours = [](const char* phase) {
            std::cout << phase << " theme=" << Palette::theme << " text=" << String::toHexString((int) Palette::text.getARGB())
                      << " hi=" << String::toHexString((int) Palette::hi.getARGB())
                      << " onScreen=" << String::toHexString((int) Palette::onScreen.getARGB())
                      << " JUCE white=" << String::toHexString((int) Colours::white.getARGB()) << std::endl;
        };
        printColours("startup");
        if (literalColours)
        {
            // Differential diagnosis: change only the two palette entries in memory.
            Palette::hi = Colour(0xffffffff);
            Palette::onScreen = Colour(0xffffffff);
            printColours("control");
        }
        const File out(argv[1]);
        require(out.createDirectory().wasOk(), "create output directory");
        const String stem(argv[2]);
        GranulumProcessor proc;
        std::vector<TextButton*> buttons;
        std::unique_ptr<AudioProcessorEditor> editor(proc.createEditor());
        editor->setSize(1080, 860);
        if (realWindow)
        {
            editor->setTopLeftPosition(25, 30);
            editor->addToDesktop(0);
            editor->setVisible(true);
            pump(400);
            auto* peer = editor->getPeer();
            require(peer != nullptr, "display did not create an editor peer");
            const auto renderers = peer->getAvailableRenderingEngines();
            std::cout << "window rendering engines: " << renderers.joinIntoString(", ")
                      << "; default index=" << peer->getCurrentRenderingEngine() << std::endl;
        }
        auto& fxEditor = static_cast<GranulumEditor&>(*editor);
        auto* delayKnob = findChild<Knob>(fxEditor, [](auto& knob) {
            return knob.target == GranulumProcessor::modIndexOf(ParamID::delayTime);
        });
        require(delayKnob != nullptr, "delay time knob exists");
        auto* division = findChild<ComboBox>(fxEditor, [&](auto& box) {
            return box.getParentComponent() == &fxEditor && delayKnob->getBounds().contains(box.getBounds().getCentre())
                && box.getNumItems() == GranulumProcessor::divisionNames().size()
                && box.getItemText(0) == GranulumProcessor::divisionNames()[0];
        });
        require(division != nullptr, "delay division selector exists");
        auto* syncParam = proc.apvts.getParameter(ParamID::delaySync);
        auto checkDelay = [&](bool active) {
            const bool synced = syncParam->getValue() > 0.5f;
            require(delayKnob->isVisible() == (active && !synced), "delay time knob visibility");
            require(division->isVisible() == (active && synced), "delay division visibility");
        };
        auto exerciseDelay = [&] {
            auto original = syncParam->getValue();
            for (float value : {1.0f, 0.0f, 1.0f}) {
                fxEditor.selectFx(1);
                syncParam->setValueNotifyingHost(value);
                pump(150);
                checkDelay(true);
                for (int tab : {1, 0, 1, 2, 1}) {
                    fxEditor.selectFx(tab);
                    checkDelay(tab == 1); // detect the transient before the next timer callback
                    pump();
                    checkDelay(tab == 1);
                }
            }
            syncParam->setValueNotifyingHost(original);
            fxEditor.selectFx(0);
            std::cout << "PASS delay mode and tab transitions: " << proc.getPresetName() << std::endl;
        };
        exerciseDelay();
        auto* bar = findChild<PresetBar>(*editor, [](auto&) { return true; });
        require(bar != nullptr, "preset bar");
        for (const String prefix : {"UNDO", "INIT", "RANDOM", "SAVE"})
        {
            auto* button = findChild<TextButton>(*editor, [&](auto& candidate) {
                const auto bounds = editor->getLocalArea(&candidate, candidate.getLocalBounds());
                return bounds.getY() < 90 && candidate.getButtonText().startsWith(prefix);
            });
            require(button != nullptr && button->isVisible(), "button " + prefix);
            buttons.push_back(button);
        }

        // Exercise the real JUCE handlers and both raster targets without desktop-input permissions.
        const auto initialName = proc.getPresetName();
        require(initialName == "INIT", "expected initial preset INIT");
        const auto barText = Rectangle<int>(36, 5, bar->getWidth() - 36 - 28 - 58 - 6 - 12, 20) * 2;
        const NativeImageType native;
        const SoftwareImageType software;
        struct Target { const char* name; const ImageType& imageType; };
        const Target targets[] {{ "native", native }, { "software", software }};
        Image before[2];
        for (size_t i = 0; i < 2; ++i)
        {
            const String mode(targets[i].name);
            const auto& type = targets[i].imageType;
            before[i] = save(*bar, out, mode + "-preset-init", type);
            verifyLabel(before[i], mode + " INIT preset", barText);
            for (auto* button : buttons)
            {
                const auto label = button->getButtonText();
                const auto slug = mode + "-" + label.replaceCharacter(' ', '-');
                const auto textRegion = button->getLocalBounds().reduced(5, 6) * 2;
                button->setState(Button::buttonNormal);
                auto normal = save(*button, out, slug + "-normal", type);
                verifyLabel(normal, slug + " normal", textRegion);
                button->setState(Button::buttonOver);
                require(button->isOver(), "hover state " + label);
                auto over = save(*button, out, slug + "-hover", type);
                verifyLabel(over, slug + " hover", textRegion);
                checkPaint(differences(normal, over, textRegion) > 25, "hover paint did not change: " + label);
                button->setState(Button::buttonNormal);
            }
        }

        const auto match = [&] (const File& f) { return f.getFileNameWithoutExtension() == stem; };
        const auto available = proc.listPresets();
        const auto preset = std::find_if(available.begin(), available.end(), match);
        require(preset != available.end(), "factory preset " + stem);
        const auto folder = preset->getParentDirectory().getFileName();
        auto pos = Point<float>((float) bar->getWidth() / 3.0f, (float) bar->getHeight() / 2.0f);
        if (realWindow)
        {
            auto click = [&](Component& component, Point<float> point) {
                const auto where = editor->getLocalPoint(&component, point);
                sendMouse(*editor, where, true);
                sendMouse(*editor, where, false);
                pump();
            };
            click(*bar, pos);
        }
        else
            bar->mouseDown(mouse(*bar, pos, 1));
        auto* browser = findChild<PresetSaveWindow>(*editor, [](auto& window) { return window.browse; });
        require(browser != nullptr, "browser did not open");
        auto* folders = findChild<PresetSaveWindow::Rows>(*browser, [](auto& rows) { return rows.folders; });
        auto* presets = findChild<PresetSaveWindow::Rows>(*browser, [](auto& rows) { return !rows.folders; });
        require(folders != nullptr && presets != nullptr, "browser rows");
        auto clickRow = [&](auto& list, int index, int clicks) {
            require(index >= 0, "required row is absent");
            auto point = Point<float>(24.0f, (float) (index * list.rowH + list.rowH / 2));
            if (realWindow)
            {
                const auto where = editor->getLocalPoint(&list, point);
                for (int click = 0; click < clicks; ++click)
                {
                    sendMouse(*editor, where, true);
                    pump(35);
                    sendMouse(*editor, where, false);
                    pump(65);
                }
            }
            else if (clicks == 1) list.mouseDown(mouse(list, point, clicks));
            else list.mouseDoubleClick(mouse(list, point, clicks));
        };
        clickRow(*folders, folders->items.indexOf(folder), 1);
        const auto row = presets->items.indexOf(stem);
        clickRow(*presets, row, 1);
        require(proc.getPresetName() == stem, "processor name after single click");
        require(proc.currentPresetFile() == *preset, "processor file after single click");
        save(*editor, out, "browser-selected", native);
        if (realWindow) pump(600);
        clickRow(*presets, row, 2);
        pump(400);
        require(!findChild<PresetSaveWindow>(*editor, [](auto& window) { return window.browse; }), "browser did not close");
        require(proc.getPresetName() == stem && proc.getPresetFolderName() == folder, "processor name/folder after close");
        std::cout << "preset state: " << initialName << " -> " << folder << '/' << stem << std::endl;
        for (size_t i = 0; i < 2; ++i)
        {
            const String mode(targets[i].name);
            const auto& type = targets[i].imageType;
            const auto loaded = save(*bar, out, mode + "-preset-selected", type);
            verifyLabel(loaded, mode + " selected preset", barText);
            checkPaint(differences(before[i], loaded, barText) > 25, "preset repaint did not change");
        }
        exerciseDelay();
        save(*editor, out, "editor-selected", native);
        if (realWindow)
        {
            auto* peer = editor->getPeer();
            const auto renderers = peer->getAvailableRenderingEngines();
            for (int index = 0; index < renderers.size(); ++index)
            {
                peer->setCurrentRenderingEngine(index);
                auto slug = "window-" + renderers[index].upToFirstOccurrenceOf(" ", false, false);
                sendMouse(*editor, {275.0f, 85.0f}, false);
                editor->repaint();
                const auto window = saveWindow(*editor, out, slug + "-selected");
                const float scale = (float) window.getWidth() / (float) editor->getWidth();
                require(std::abs((float) window.getHeight() - scale * (float) editor->getHeight()) <= 2.0f,
                        "native window capture dimensions");
                const auto presetRegion = (editor->getLocalArea(bar, barText / 2) * scale).getIntersection(window.getBounds());
                verifyLabel(window, slug + " selected preset", presetRegion);
                for (auto* button : buttons)
                {
                    const auto centre = editor->getLocalPoint(button, button->getLocalBounds().getCentre()).toFloat();
                    sendMouse(*editor, centre, false);
                    pump();
                    checkPaint(button->isOver(), "window hover: " + button->getButtonText());
                    const auto label = button->getButtonText();
                    const auto hovered = saveWindow(*editor, out, slug + "-hover-" + label.replaceCharacter(' ', '-'));
                    const auto labelRegion = (editor->getLocalArea(button, button->getLocalBounds().reduced(5, 6)) * scale)
                        .getIntersection(hovered.getBounds());
                    verifyLabel(window, slug + " " + label + " normal", labelRegion);
                    verifyLabel(hovered, slug + " " + label + " hover", labelRegion);
                    verifyLabel(hovered, slug + " preset while hovering " + label, presetRegion);
                }
            }
        }
        int filterCases = 0, filterTransient = 0, filterSettled = 0, lfoCases = 0, lfoErrors = 0, presetsChecked = 0;
        auto getKnob = [&](const char* id) {
            const int target = GranulumProcessor::modIndexOf(id);
            require(target >= 0, String("unmapped control: ") + id);
            auto* k = findChild<Knob>(fxEditor, [&](auto& knob) { return knob.target == target; });
            require(k != nullptr, String("missing control: ") + id);
            return k;
        };
        auto* reso1 = getKnob(ParamID::reso);
        auto* reso2 = getKnob(ParamID::reso2);
        auto selectAndCheck = [&](int slot,int mode1,int mode2) {
            fxEditor.selectFilter(slot);
            auto correct = [&] {
                return reso1->isVisible() == (slot == 0 && mode1 != FilterUnit::Peak)
                    && reso2->isVisible() == (slot == 1 && mode2 != FilterUnit::Peak);
            };
            std::vector<std::pair<Component*,bool>> before;
            for (auto* child : fxEditor.getChildren()) before.emplace_back(child, child->isVisible());
            bool immediate = correct();
            pump(110);
            int changed = 0;
            for (auto& item : before) if (item.first->isVisible() != item.second) ++changed;
            if (!immediate || changed) {
                ++filterTransient;
                std::cout << "FILTER transient: tab=" << slot+1 << " modes=" << mode1 << "," << mode2
                          << " resoCorrect=" << immediate << " correctedControls=" << changed << std::endl;
            }
            if (!correct()) ++filterSettled;
            ++filterCases;
        };
        for (int mode1=0;mode1<FilterUnit::typeNames().size();++mode1) {
            int mode2 = (mode1+1)%FilterUnit::typeNames().size();
            for(auto entry : {std::make_pair(ParamID::ftype,mode1),std::make_pair(ParamID::ftype2,mode2)}) {
                auto* param = proc.apvts.getParameter(entry.first);
                param->setValueNotifyingHost(param->convertTo0to1((float)entry.second));
            }
            pump(110);
            for (int slot : {0,1,1,0}) selectAndCheck(slot,mode1,mode2);
        }
        for (int mode : {0,1}) {
            for(int i=0;i<kNumLfos;++i) proc.apvts.getParameter(ParamID::lfo(i,"Sync"))->setValueNotifyingHost((float)mode);
            pump(110);
            for (int slot : {0,1,2,3,4,0}) {
                if (slot==3) fxEditor.showAmp();
                else if(slot==4) fxEditor.showLinks();
                else findChild<LfoTab>(fxEditor,[&](auto& t){return t.index==slot;})->onSelect(slot);
                for (int sample : {0,1}) {
                    if(sample) pump(110);
                    int rate=0,div=0;
                    for(auto* child:fxEditor.getChildren()) if(auto* k=dynamic_cast<Knob*>(child); k && k->isVisible()) {
                        rate += k->slider.getTooltip().startsWith("RATE in Hz");
                        div += k->slider.getTooltip().startsWith("RATE in note values");
                    }
                    ++lfoCases;
                    if(rate != (slot<3 && mode==0) || div != (slot<3 && mode==1)) ++lfoErrors;
                }
            }
        }
        fxEditor.selectFx(1);
        for (const auto& file: proc.listPresets()) {
            require(proc.loadPreset(file), "load " + file.getFileName());
            pump(110);
            checkDelay(true);
            require(proc.getPresetName()==file.getFileNameWithoutExtension(), "preset name: " + file.getFileName());
            ++presetsChecked;
        }
        std::cout << "AUDIT filterCases=" << filterCases << " filterTransient=" << filterTransient
                  << " filterSettledErrors=" << filterSettled << " lfoCases=" << lfoCases
                  << " lfoErrors=" << lfoErrors << " presetsChecked=" << presetsChecked << std::endl;
        require(presetsChecked == 38, "factory preset count");
        failures += filterTransient + filterSettled + lfoErrors;
        std::cout << (failures == 0 ? "PASS: " : "FAIL: ") << SystemStats::getOperatingSystemName()
                  << ", paint failures=" << failures << std::endl;
        return failures == 0 ? 0 : 1;
    }
    catch (const std::exception& e)
    {
        std::cerr << "FAIL: " << e.what() << std::endl;
        return 1;
    }
}
