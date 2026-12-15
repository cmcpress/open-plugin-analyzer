// SPDX-License-Identifier: AGPL-3.0-only
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
class ReferenceGain final : public juce::AudioProcessor {
    juce::AudioParameterFloat* gain=nullptr,*shape=nullptr;
    float previous[2]={};
    std::atomic<bool> editorAttached{false};
    std::atomic<float> settledShape{0.f};
    // A controller-dependent effect whose DSP shape updates only after the
    // message loop is dispatched. Immediate automation readback is not enough.
    class View final:public juce::AudioProcessorEditor,private juce::Timer {
        ReferenceGain& owner;
        void timerCallback()override{owner.settledShape.store(owner.shape->get());}
    public:
        explicit View(ReferenceGain& p):AudioProcessorEditor(p),owner(p){
            setSize(320,180);owner.settledShape.store(owner.shape->get());owner.editorAttached.store(true);startTimer(20);
        }
        ~View() override{stopTimer();owner.editorAttached.store(false);}
        void paint(juce::Graphics& g) override{g.fillAll(juce::Colours::darkgrey);g.setColour(juce::Colours::white);g.drawText("Editor-dependent EQ fixture",getLocalBounds(),juce::Justification::centred);}
    };
public:
    ReferenceGain():AudioProcessor(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true)
        .withOutput("Output",juce::AudioChannelSet::stereo(),true)) {
        gain=new juce::AudioParameterFloat(juce::ParameterID{"gain",1},"Gain",0.0f,1.0f,0.5f);addParameter(gain);
        shape=new juce::AudioParameterFloat(juce::ParameterID{"shape",1},"Shape",0.0f,1.0f,0.0f);addParameter(shape);
    }
    const juce::String getName() const override { return "OPA Reference Gain"; }
    void prepareToPlay(double,int) override {reset();}
    void reset() override {previous[0]=previous[1]=0;}
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        auto in=l.getMainInputChannelSet(),out=l.getMainOutputChannelSet();
        return in==out&&(in==juce::AudioChannelSet::mono()||in==juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
        const auto activeShape=editorAttached.load()?settledShape.load():0.f;
        for(int c=0;c<b.getNumChannels();++c)for(int i=0;i<b.getNumSamples();++i){auto x=b.getSample(c,i);b.setSample(c,i,gain->get()*(x+activeShape*previous[c]));previous[c]=x;}
    }
    bool acceptsMidi() const override {return false;}
    bool producesMidi() const override {return false;}
    bool isMidiEffect() const override {return false;}
    double getTailLengthSeconds() const override {return 0;}
    bool hasEditor() const override {return true;}
    juce::AudioProcessorEditor* createEditor() override {return new View(*this);}
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {return "Default";}
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& b) override {juce::MemoryOutputStream out(b,false);// Deliberately incomplete opaque state: simulate an EQ control lost in serialization.
        out.writeFloat(gain->get());}
    void setStateInformation(const void* data,int size) override {if(size==4||size==8){juce::MemoryInputStream in(data,static_cast<size_t>(size),false);gain->setValueNotifyingHost(in.readFloat());shape->setValueNotifyingHost(size==8?in.readFloat():0.f);}}
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {return new ReferenceGain();}
