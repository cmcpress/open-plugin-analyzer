// SPDX-License-Identifier: AGPL-3.0-only
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_core/juce_core.h>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <atomic>
#include <memory>
#include <thread>
using namespace juce;
namespace {
const Colour bg(0xff14171c), panel(0xff20252d), ink(0xffe0e5eb), muted(0xffa3aebc), accent(0xff55d6b7);
String executable(const String& name) {
    auto dir=File::getSpecialLocation(File::currentExecutableFile).getParentDirectory();
   #if JUCE_WINDOWS
    return dir.getChildFile(name+".exe").getFullPathName();
   #else
    return dir.getChildFile(name).getFullPathName();
   #endif
}
struct Result {int code=-1;String output;};
Result runWorker(StringArray args, int timeoutMs) {
    ChildProcess process;
    if(!process.start(args,ChildProcess::wantStdOut|ChildProcess::wantStdErr))
        return {-1,"Could not launch worker. Keep the supplied executables together."};
    // Supervisor owns the deadline; drain output while it runs to avoid pipe deadlock.
    String output;
    char buffer[4096];
    for(;;) {
        int n=process.readProcessOutput(buffer,sizeof buffer);
        if(n<=0)break;
        if(output.getNumBytesAsUTF8()<1024*1024) output+=String::fromUTF8(buffer,n);
    }
    if(!process.waitForProcessToFinish(timeoutMs)) {
        process.kill();return {124,"Worker wait timed out."};
    }
    return {static_cast<int>(process.getExitCode()),output};
}
StringArray supervised(const String& tool,const StringArray& args,int ms) {
    StringArray cmd{executable("opa_supervise"),String(ms),executable(tool)};
    cmd.addArray(args);return cmd;
}
String field(const String& s,const String& key) {
    for(auto& line:StringArray::fromLines(s))
        if(line.startsWith(key+"="))return line.fromFirstOccurrenceOf("=",false,false).trim();
    return {};
}
class MainView final : public Component, private ListBoxModel {
    LookAndFeel_V4 theme;
    Label title,sub,heading,status,details;
    TextButton discover{"Discover"},browse{"Add plugin"},reference{"Reference test"},measure{"Measure"},inspect{"Inspect types"};
    ListBox list{"Plugins",this};
    ComboBox types;
    TextEditor log;
    StringArray paths;
    std::unique_ptr<FileChooser> chooser;
    std::thread worker;
    bool busy=false;
    String currentPath;
    String gain="—",thd="—",latency="—",frequency="—";
    bool valid=false;
    void setBusy(bool b) {
        busy=b; discover.setEnabled(!b);browse.setEnabled(!b);reference.setEnabled(!b);
        list.setEnabled(!b);types.setEnabled(!b);
        inspect.setEnabled(!b&&currentPath.isNotEmpty());measure.setEnabled(!b&&types.getSelectedId()>0);
    }
    void addPath(String p) {
        if(p.isEmpty()||paths.contains(p))return;
        paths.add(p);list.updateContent();list.repaint();
    }
    void clearResult(){valid=false;gain=thd=latency=frequency="—";repaint();}
    void handleMeasurement(Result r) {
        log.setText(r.output,false);
        auto g=field(r.output,"gain_db"),t=field(r.output,"thd_ratio"),l=field(r.output,"latency_samples"),f=field(r.output,"frequency_hz");
        if(r.code!=0||g.isEmpty()||t.isEmpty()||l.isEmpty()||f.isEmpty()){
            clearResult();status.setText("Measurement failed (status "+String(r.code)+")",dontSendNotification);return;
        }
        gain=String(g.getDoubleValue(),3)+" dB";
        thd=String(t.getDoubleValue()*100,6)+" %";
        latency=l+" samples";frequency=String(f.getDoubleValue(),2)+" Hz";valid=true;
        status.setText("Measurement complete",dontSendNotification);repaint();
    }
    void launch(String label,StringArray args,int timeout,std::function<void(Result)> done) {
        if(busy)return;
        if(worker.joinable())worker.join();
        setBusy(true);status.setText(label,dontSendNotification);log.clear();
        Component::SafePointer<MainView> safe(this);
        worker=std::thread([safe,args=std::move(args),timeout,done=std::move(done)]()mutable{
            auto r=runWorker(args,timeout);
            MessageManager::callAsync([safe,r=std::move(r),done=std::move(done)]()mutable{
                if(auto* self=safe.getComponent()){done(std::move(r));self->setBusy(false);}
            });
        });
    }
    bool clap()const{return currentPath.endsWithIgnoreCase(".clap");}
    String tool()const{return clap()?"opa_clap_probe":"opa_probe";}
    void scanTypes() {
        if(currentPath.isEmpty())return;
        types.clear();clearResult();
        launch("Inspecting plugin in worker…",supervised(tool(),{"--scan",currentPath},30000),35000,
            [this](Result r){
                log.setText(r.output,false);
                if(r.code==0) {
                    for(auto& line:StringArray::fromLines(r.output)){
                        auto tab=line.indexOfChar('\t');if(tab<=0)continue;
                        auto index=line.substring(0,tab);
                        if(index.containsOnly("0123456789")&&index.getIntValue()<100000)
                            types.addItem(line.substring(tab+1).upToFirstOccurrenceOf("\t",false,false),index.getIntValue()+1);
                    }
                    if(types.getNumItems()>0)types.setSelectedItemIndex(0,dontSendNotification);
                }
                status.setText(types.getNumItems()>0?"Choose a plugin type and measure":"No usable types returned (status "+String(r.code)+")",dontSendNotification);
            });
    }
    int getNumRows() override{return paths.size();}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected)override{
        if(row<0||row>=paths.size())return;
        if(selected)g.fillAll(Colour(0xff2c4948));
        g.setColour(ink);g.setFont(14.0f);
        auto p=File(paths[row]);
        g.drawFittedText(p.getFileName(),10,2,w-20,h-4,Justification::centredLeft,1);
    }
    void selectedRowsChanged(int row)override{
        currentPath=paths[row];types.clear();clearResult();
        details.setText(currentPath.isEmpty()?"Select a plugin candidate":currentPath,dontSendNotification);
        setBusy(busy);
    }
public:
    MainView(){
        theme.setColour(ResizableWindow::backgroundColourId,bg);
        theme.setColour(ListBox::backgroundColourId,panel);
        theme.setColour(TextButton::buttonColourId,panel.brighter(0.12f));
        theme.setColour(TextButton::textColourOffId,ink);
        theme.setColour(ComboBox::backgroundColourId,panel);
        theme.setColour(ComboBox::textColourId,ink);
        theme.setColour(TextEditor::backgroundColourId,panel);
        theme.setColour(TextEditor::textColourId,muted);
        setLookAndFeel(&theme);
        for(auto* c:std::initializer_list<Component*>{&title,&sub,&heading,&status,&details,&discover,&browse,&reference,&measure,&inspect,&list,&types,&log})addAndMakeVisible(c);
        title.setText("OpenPluginAnalyzer",dontSendNotification);title.setFont(26.0f);title.setColour(Label::textColourId,ink);
        sub.setText("PRE-ALPHA 0.0.5  /  OFFLINE AUDIO MEASUREMENT",dontSendNotification);sub.setColour(Label::textColourId,muted);
        heading.setText("PLUGIN LIBRARY",dontSendNotification);heading.setColour(Label::textColourId,accent);
        details.setText("Select a plugin candidate",dontSendNotification);details.setColour(Label::textColourId,muted);
        status.setText("Ready — discover plugins or run a reference test",dontSendNotification);status.setColour(Label::textColourId,accent);
        log.setMultiLine(true);log.setReadOnly(true);log.setScrollbarsShown(true);
        list.setRowHeight(30);types.setTextWhenNothingSelected("Inspect types first");
        types.onChange=[this]{setBusy(busy);};
        discover.onClick=[this]{
            launch("Discovering plugin files…",supervised("opa_discover",{},15000),20000,[this](Result r){
                if(r.code==0)for(auto& p:StringArray::fromLines(r.output))
                    if(p.endsWithIgnoreCase(".vst3")||p.endsWithIgnoreCase(".clap"))addPath(p);
                log.setText(r.output,false);status.setText("Discovered "+String(paths.size())+" candidates (status "+String(r.code)+")",dontSendNotification);
            });
        };
        browse.onClick=[this]{
            chooser=std::make_unique<FileChooser>("Choose a VST3 or CLAP file or bundle",File{},"*");
            chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::canSelectDirectories,
                [safe=Component::SafePointer<MainView>(this)](const FileChooser& fc){
                    if(auto* self=safe.getComponent()) {
                        auto f=fc.getResult();if(f==File{})return;
                        if(f.hasFileExtension("vst3;clap")){self->addPath(f.getFullPathName());self->list.selectRow(self->paths.indexOf(f.getFullPathName()));}
                        else self->status.setText("Choose a .vst3 or .clap file or bundle",dontSendNotification);
                    }
                });
        };
        reference.onClick=[this]{clearResult();launch("Measuring reference gain…",supervised("opa_probe",{"--reference"},30000),35000,[this](Result r){handleMeasurement(std::move(r));});};
        inspect.onClick=[this]{scanTypes();};
        measure.onClick=[this]{
            clearResult();
            launch("Measuring plugin in isolated worker…",supervised(tool(),{clap()?"--clap":"--vst3",currentPath,String(types.getSelectedId()-1)},30000),35000,
                [this](Result r){handleMeasurement(std::move(r));});
        };
        setBusy(false);
        setSize(1060,680);
    }
    ~MainView() override {
        chooser.reset();
        if(worker.joinable())worker.join();
        setLookAndFeel(nullptr);
    }
    void paint(Graphics& g) override{
        g.fillAll(bg);
        auto area=getLocalBounds().reduced(20);
        area.removeFromTop(92);area.removeFromLeft(300);
        auto cards=area.removeFromTop(120).reduced(0,8);
        String labels[]={"GAIN","THD","LATENCY","FREQUENCY"};
        String values[]={gain,thd,latency,frequency};
        for(int i=0;i<4;++i){
            auto r=cards.removeFromLeft(cards.getWidth()/(4-i)).reduced(4);
            g.setColour(panel);g.fillRoundedRectangle(r.toFloat(),8);
            g.setColour(muted);g.setFont(13.0f);g.drawText(labels[i],r.reduced(12).removeFromTop(24),Justification::centredLeft);
            g.setColour(valid?accent:ink);g.setFont(21.0f);g.drawFittedText(values[i],r.reduced(12).withTrimmedTop(26),Justification::centredLeft,1);
        }
    }
    void resized() override{
        auto r=getLocalBounds().reduced(20);
        title.setBounds(r.removeFromTop(38));sub.setBounds(r.removeFromTop(25));r.removeFromTop(12);
        auto left=r.removeFromLeft(280);r.removeFromLeft(20);
        heading.setBounds(left.removeFromTop(30));
        auto buttons=left.removeFromTop(34);discover.setBounds(buttons.removeFromLeft(buttons.getWidth()/2).reduced(2));browse.setBounds(buttons.reduced(2));
        left.removeFromTop(8);list.setBounds(left);
        r.removeFromTop(137);
        details.setBounds(r.removeFromTop(32));
        auto controls=r.removeFromTop(38);
        inspect.setBounds(controls.removeFromLeft(115).reduced(2));types.setBounds(controls.removeFromLeft(juce::jmax(120,controls.getWidth()-230)).reduced(2));
        measure.setBounds(controls.removeFromLeft(110).reduced(2));reference.setBounds(controls.reduced(2));
        r.removeFromTop(8);status.setBounds(r.removeFromTop(28));
        log.setBounds(r);
    }
};
class Window final:public DocumentWindow{
public:
    Window():DocumentWindow("OpenPluginAnalyzer",bg,DocumentWindow::allButtons){
        setUsingNativeTitleBar(true);setContentOwned(new MainView(),true);
        setResizable(true,true);setResizeLimits(900,560,2400,1600);centreWithSize(1060,680);setVisible(true);
    }
    void closeButtonPressed()override{JUCEApplication::getInstance()->systemRequestedQuit();}
};
class App final:public JUCEApplication{
    std::unique_ptr<Window> window;
public:
    const String getApplicationName()override{return "OpenPluginAnalyzer";}
    const String getApplicationVersion()override{return "0.0.5";}
    void initialise(const String& commandLine)override{
        if(commandLine.contains("--smoke-test")){
            {MainView view;view.setSize(1060,680);auto image=view.createComponentSnapshot(view.getLocalBounds());
             auto result=runWorker(supervised("opa_probe",{"--reference"},15000),20000);
             auto value=field(result.output,"gain_db");
             if(image.isNull()||result.code!=0||value.isEmpty()||std::abs(value.getDoubleValue()+6.02059991)>0.000001)setApplicationReturnValue(1);}
            quit();return;
        }
        window=std::make_unique<Window>();
    }
    void shutdown()override{window.reset();}
};
}
START_JUCE_APPLICATION(App)
