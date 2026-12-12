// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/hardware_capture.hpp"
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <optional>

namespace opa {
class HardwareRecorder final:public juce::AudioIODeviceCallback {
public:
    HardwareStimulus stimulus;
    std::vector<double> captured[2];
    int output=0,inputs=1;
    std::atomic<std::size_t> position{0};
    // 0 active, 1 completed, 2 clipped, 3 interrupted
    std::atomic<int> state{3};
    void configure(HardwareStimulus s,int out,int in){
        stimulus=std::move(s);output=out;inputs=in;
        for(auto& v:captured)v.assign(stimulus.samples.size(),0.);
        position.store(0);state.store(0);
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* d)override{
        if(!d||std::abs(d->getCurrentSampleRate()-stimulus.rate)>.01||
           d->getActiveOutputChannels().countNumberOfSetBits()<=output||
           d->getActiveInputChannels().countNumberOfSetBits()<inputs)state.store(3);
    }
    void audioDeviceStopped()override{int active=0;state.compare_exchange_strong(active,3);}
    void audioDeviceError(const juce::String&)override{int active=0;state.compare_exchange_strong(active,3);}
    void audioDeviceIOCallbackWithContext(const float* const* in,int ni,float* const* out,int no,int count,const juce::AudioIODeviceCallbackContext&)override{
        for(int c=0;c<no;++c)if(out[c])std::fill_n(out[c],count,0.f);
        if(state.load()!=0||count<=0)return;
        float* target=nullptr;int j=0;
        for(int c=0;c<no;++c)if(out[c]){if(j++==output)target=out[c];}
        const float* source[2]={};j=0;
        for(int c=0;c<ni&&j<inputs;++c)if(in[c])source[j++]=in[c];
        if(!target||j<inputs){state.store(3);return;}
        auto offset=position.load();auto n=std::min<std::size_t>(count,stimulus.samples.size()-offset);
        for(int c=0;c<inputs;++c)for(std::size_t i=0;i<n;++i){
            auto v=source[c][i];if(!std::isfinite(v)||std::abs(v)>=.999f){state.store(2);return;}
            captured[c][offset+i]=v;
        }
        for(std::size_t i=0;i<n;++i)target[i]=static_cast<float>(stimulus.samples[offset+i]);
        position.store(offset+n);
        if(offset+n==stimulus.samples.size())state.store(1);
    }
};
class HardwareView final:public juce::Component,private juce::Timer {
    juce::LookAndFeel_V4 theme;
    juce::AudioDeviceManager devices;
    std::unique_ptr<juce::AudioDeviceSelectorComponent> selector;
    juce::Label title,warning,status,levelLabel,outputLabel,inputLabel,signalLabel;
    juce::ComboBox level,output,input,signal;
    juce::ToggleButton armed{"I have checked routing, levels and disabled monitoring"};
    juce::TextButton calibrate{"Calibrate loopback"},capture{"Capture hardware"},stop{"STOP"},exportData{"Export capture"};
    HardwareRecorder recorder;
    bool running=false,calibrationRun=false,valid=false;
    int captureInput=0,captureOutput=0,captureInputs=1,captureLevel=-36;
    juce::String captureRoute,baselineRoute,description;
    double startTime=0;
    std::optional<HardwareCalibration> baseline,detected;
    ResponseResult baselineResponse{},response{},corrected{};
    std::unique_ptr<juce::FileChooser> chooser;
    void setStatus(juce::String s){status.setText(s,juce::dontSendNotification);}
    juce::String route()const{
        auto* d=devices.getCurrentAudioDevice();if(!d)return {};
        auto setup=devices.getAudioDeviceSetup();
        return devices.getCurrentAudioDeviceType()+" | "+setup.inputDeviceName+" -> "+setup.outputDeviceName+
            " | "+juce::String(d->getCurrentSampleRate(),0)+" Hz | block "+juce::String(d->getCurrentBufferSizeSamples())+
            " | in "+d->getActiveInputChannels().toString(2)+" | out "+d->getActiveOutputChannels().toString(2)+
            " | selected "+juce::String(output.getSelectedId())+"/"+juce::String(input.getSelectedId());
    }
    void refresh(){
        bool ready=devices.getCurrentAudioDevice()!=nullptr;
        calibrate.setEnabled(!running&&ready&&armed.getToggleState());
        capture.setEnabled(!running&&ready&&armed.getToggleState()&&baseline.has_value()&&route()==baselineRoute);
        stop.setEnabled(running);exportData.setEnabled(!running&&valid);
        for(auto* c:std::initializer_list<juce::Component*>{selector.get(),&level,&output,&input,&signal,&armed})if(c)c->setEnabled(!running);
    }
    void finish(bool cancel=false){
        if(!running)return;
        devices.removeAudioCallback(&recorder);running=false;
        auto result=recorder.state.load();armed.setToggleState(false,juce::dontSendNotification);
        if(cancel||result!=1){valid=false;setStatus(cancel?"Stopped - output silenced.":result==2?"Stopped: return clipped. Lower hardware/interface gain.":"Capture interrupted or device/route changed.");refresh();return;}
        try{
            if(route()!=captureRoute)throw std::runtime_error("Audio routing changed during capture");
            auto& s=recorder.stimulus;auto& y=recorder.captured[captureInput];
            detected.reset();response={};corrected={};
            if(calibrationRun){
                auto c=estimateHardwareLoopback(s,y);auto r=hardwareResponse(s,y,c.delay);
                if(r.points.size()<10)throw std::runtime_error("Insufficient calibration response");
                baseline=c;baselineResponse=std::move(r);baselineRoute=captureRoute;
                detected=c;response=baselineResponse;
                setStatus("Loopback: "+juce::String(c.delay)+" samples | correlation "+juce::String(c.correlation,3)+" | gain "+juce::String(c.gainDb,2)+" dB | silence RMS "+juce::String(c.noiseDbfs,1)+" dBFS");
            }else{
                if(!baseline||baselineRoute!=captureRoute)throw std::runtime_error("Calibrate this route first");
                try{detected=estimateHardwareLoopback(s,y);}catch(const std::exception&){}
                if(s.period){
                    response=hardwareResponse(s,y,baseline->delay);
                    std::size_t j=0;corrected.latencySamples=baseline->delay;
                    for(auto& q:response.points){
                        while(j<baselineResponse.points.size()&&baselineResponse.points[j].hz<q.hz)++j;
                        if(j==baselineResponse.points.size())break;
                        auto& b=baselineResponse.points[j];if(b.hz!=q.hz||b.db<-80)continue;
                        corrected.points.push_back({q.hz,q.db-b.db,std::remainder(q.phaseDegrees-b.phaseDegrees,360.),q.unwrappedDegrees-b.unwrappedDegrees});
                    }
                }
                setStatus("Capture complete. Raw audio retained. Aligned by loopback: "+juce::String(baseline->delay)+" samples. "+(detected?"DUT pilot: "+juce::String(detected->delay)+" samples.":juce::String("DUT pilot not reliably detected.")));
            }
            valid=true;
        }catch(const std::exception& e){valid=false;setStatus(juce::String::fromUTF8(e.what()));}
        refresh();repaint();
    }
    void begin(bool loopback){
        if(running||!armed.getToggleState())return;
        auto* d=devices.getCurrentAudioDevice();if(!d){setStatus("Select and open an audio device first.");return;}
        try{
            auto rate=d->getCurrentSampleRate();
            if(!std::isfinite(rate)||rate<8000||rate>192000||std::abs(rate-std::round(rate))>.01)throw std::runtime_error("Unsupported audio device sample rate");
            captureInputs=std::min(2,d->getActiveInputChannels().countNumberOfSetBits());
            captureInput=input.getSelectedId()-1;captureOutput=output.getSelectedId()-1;
            if(captureInput<0||captureInput>=captureInputs||captureOutput<0||captureOutput>=d->getActiveOutputChannels().countNumberOfSetBits())throw std::runtime_error("Select an enabled input and output channel");
            captureRoute=route();if(!loopback&&(!baseline||captureRoute!=baselineRoute))throw std::runtime_error("Calibrate the selected route first");
            auto kind=loopback?NullSignal::white:signal.getSelectedId()==1?NullSignal::white:signal.getSelectedId()==2?NullSignal::sweep:signal.getSelectedId()==3?NullSignal::multitone:signal.getSelectedId()==4?NullSignal::sine:NullSignal::impulse;
            captureLevel=level.getSelectedId()-101;
            recorder.configure(makeHardwareStimulus(static_cast<unsigned>(rate),std::pow(10.,captureLevel/20.),kind),captureOutput,captureInputs);
            calibrationRun=loopback;valid=false;response={};corrected={};description=loopback?"Loopback broadband":signal.getText();
            if(loopback){baseline.reset();baselineResponse={};baselineRoute.clear();}
            running=true;startTime=juce::Time::getMillisecondCounterHiRes();
            setStatus(loopback?"Calibrating: output is active...":"Capturing: output is active...");
            devices.addAudioCallback(&recorder);refresh();repaint();
        }catch(const std::exception& e){setStatus(juce::String::fromUTF8(e.what()));armed.setToggleState(false,juce::dontSendNotification);refresh();}
    }
    void timerCallback()override{
        if(running){
            auto elapsed=juce::Time::getMillisecondCounterHiRes()-startTime;
            if(recorder.state.load()!=0){finish();return;}
            if(elapsed>1000.*recorder.stimulus.samples.size()/recorder.stimulus.rate+10000){finish(true);setStatus("Timed out - audio output stopped.");return;}
            setStatus("Output active | "+juce::String(100.*recorder.position.load()/recorder.stimulus.samples.size(),0)+"% | STOP cancels");
        }else refresh();
    }
    static std::filesystem::path path(const juce::File& f){return std::filesystem::u8path(f.getFullPathName().toStdString());}
    void save(){
        if(!valid||running)return;
        chooser=std::make_unique<juce::FileChooser>("Choose a parent folder for hardware capture",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectDirectories,[safe=juce::Component::SafePointer<HardwareView>(this)](const juce::FileChooser& c){
            auto* self=safe.getComponent();if(!self||!self->valid||self->running)return;auto parent=c.getResult();if(parent==juce::File{})return;
            try{
                auto folder=parent.getChildFile("OPA-hardware-"+juce::Uuid().toString());
                if(folder.createDirectory().failed())throw std::runtime_error("Cannot create capture folder");
                auto& s=self->recorder.stimulus;
                writeFloatWav(path(folder.getChildFile("excitation.wav")),s.rate,s.samples);
                if(self->captureInputs==2)writeStereoFloatWav(path(folder.getChildFile("return-stereo.wav")),s.rate,self->recorder.captured[0],self->recorder.captured[1]);
                else writeFloatWav(path(folder.getChildFile("return-mono.wav")),s.rate,self->recorder.captured[0]);
                auto delay=self->baseline?self->baseline->delay:0;
                writeFloatWav(path(folder.getChildFile("payload-input.wav")),s.rate,std::span<const double>(s.samples).subspan(s.payloadStart,s.payloadLength));
                writeFloatWav(path(folder.getChildFile("payload-return-aligned.wav")),s.rate,std::span<const double>(self->recorder.captured[self->captureInput]).subspan(s.payloadStart+delay,s.payloadLength));
                auto writeResponse=[&](const char* name,const ResponseResult& r){
                    if(r.points.empty())return;
                    std::ofstream f(path(folder.getChildFile(name)));f.imbue(std::locale::classic());f<<std::setprecision(12)<<"frequency_hz,magnitude_db,wrapped_phase_deg,unwrapped_phase_deg\n";
                    for(auto& q:r.points)f<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';
                    f.close();if(!f)throw std::runtime_error("Cannot write response CSV");
                };
                writeResponse("measured-response.csv",self->response);writeResponse("loopback-response.csv",self->baselineResponse);writeResponse("loopback-relative-response.csv",self->corrected);
                std::ofstream meta(path(folder.getChildFile("capture.txt")));meta.imbue(std::locale::classic());meta<<std::setprecision(12)<<"route="<<self->captureRoute.toStdString()<<"\ntest="<<self->description.toStdString()<<"\nsample_rate="<<s.rate<<"\npeak_dbfs="<<self->captureLevel<<"\nselected_output_ordinal="<<self->captureOutput+1<<"\nselected_input_ordinal="<<self->captureInput+1<<"\nreturn_channels="<<self->captureInputs<<"\npilot_start="<<s.pilotStart<<"\npilot_length="<<s.pilotLength<<"\npayload_start="<<s.payloadStart<<"\npayload_length="<<s.payloadLength<<"\nperiod="<<s.period<<"\nloopback_delay_samples="<<delay<<"\n";
                if(self->baseline)meta<<"loopback_correlation="<<self->baseline->correlation<<"\nloopback_gain_db="<<self->baseline->gainDb<<"\nloopback_silence_rms_dbfs="<<self->baseline->noiseDbfs<<'\n';
                if(self->detected)meta<<"detected_pilot_delay_samples="<<self->detected->delay<<"\ndetected_pilot_correlation="<<self->detected->correlation<<'\n';
                meta.close();if(!meta)throw std::runtime_error("Cannot write metadata");
                self->setStatus("Exported: "+folder.getFullPathName());
            }catch(const std::exception& e){self->setStatus(juce::String::fromUTF8(e.what()));}
        });
    }
public:
    HardwareView(){
        theme.setColour(juce::ResizableWindow::backgroundColourId,juce::Colour(0xff14171c));setLookAndFeel(&theme);
        title.setText("HARDWARE CAPTURE / LOOPBACK CALIBRATION",juce::dontSendNotification);title.setFont(juce::FontOptions(19.f));
        warning.setText("Line-level connections only. Turn down interface outputs, disconnect speakers/headphones, disable direct/DAW monitoring and phantom power. Never connect a power-amplifier output directly. Do not use the device Test tone. Capture output requires arming.",juce::dontSendNotification);
        warning.setColour(juce::Label::textColourId,juce::Colour(0xffffc67a));warning.setJustificationType(juce::Justification::centredLeft);
        auto error=devices.initialise(2,2,nullptr,true);
        selector=std::make_unique<juce::AudioDeviceSelectorComponent>(devices,1,2,1,2,false,false,false,false);
        for(auto* c:std::initializer_list<juce::Component*>{&title,&warning,&status,selector.get(),&levelLabel,&outputLabel,&inputLabel,&signalLabel,&level,&output,&input,&signal,&armed,&calibrate,&capture,&stop,&exportData})addAndMakeVisible(c);
        levelLabel.setText("Output peak",juce::dontSendNotification);outputLabel.setText("Output*",juce::dontSendNotification);inputLabel.setText("Return*",juce::dontSendNotification);signalLabel.setText("Test signal",juce::dontSendNotification);
        for(int db:{-60,-48,-36,-30,-24,-18,-12})level.addItem(juce::String(db)+" dBFS",db+101);level.setSelectedId(65);
        for(int i=1;i<=2;++i){output.addItem(juce::String(i),i);input.addItem(juce::String(i),i);}output.setSelectedId(1);input.setSelectedId(1);
        output.setTooltip("Ordinal within enabled output channels");input.setTooltip("Ordinal within enabled inputs; both enabled returns are captured");
        signal.addItem("Periodic broadband",1);signal.addItem("Log sweep",2);signal.addItem("Multitone",3);signal.addItem("1 kHz sine",4);signal.addItem("Impulse",5);signal.setSelectedId(1);
        armed.onClick=[this]{refresh();};output.onChange=input.onChange=[this]{armed.setToggleState(false,juce::dontSendNotification);refresh();};
        calibrate.onClick=[this]{begin(true);};capture.onClick=[this]{begin(false);};stop.onClick=[this]{finish(true);};exportData.onClick=[this]{save();};
        setStatus(error.isEmpty()?"Select route. Connect output directly to return for loopback calibration. *Enabled-channel order.":error);
        refresh();startTimer(100);
    }
    ~HardwareView()override{stopTimer();if(running)finish(true);chooser.reset();selector.reset();devices.closeAudioDevice();setLookAndFeel(nullptr);}
    void shutdown(){if(running)finish(true);armed.setToggleState(false,juce::dontSendNotification);devices.closeAudioDevice();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff14171c));
        auto r=getLocalBounds().reduced(14).withTrimmedTop(438).withTrimmedBottom(58).toFloat();
        if(r.getHeight()<30)return;
        g.setColour(juce::Colour(0xff20252d));g.fillRoundedRectangle(r,5);
        auto inner=r.reduced(38,24);if(inner.getHeight()<20)return;
        auto& points=corrected.points.empty()?response.points:corrected.points;
        g.setColour(juce::Colours::lightgrey);g.setFont(12.f);
        g.drawText(corrected.points.empty()?"Measured broadband magnitude (includes converters)":"Loopback-relative magnitude (integer delay removed)",r.removeFromTop(22).toNearestInt(),juce::Justification::centred);
        if(points.empty())return;
        double lo=-36,hi=12;for(auto& q:points){lo=std::min(lo,q.db);hi=std::max(hi,q.db);}
        auto X=[&](double f){return inner.getX()+inner.getWidth()*static_cast<float>(std::log(f/20)/std::log(1000.));};
        auto Y=[&](double db){return inner.getBottom()-inner.getHeight()*static_cast<float>((db-lo)/(hi-lo));};
        for(int i=0;i<=4;++i){auto db=lo+(hi-lo)*i/4;g.setColour(juce::Colour(0xff37404a));g.drawHorizontalLine(static_cast<int>(Y(db)),inner.getX(),inner.getRight());g.setColour(juce::Colours::lightgrey);g.drawText(juce::String(db,0),0,static_cast<int>(Y(db))-7,48,14,juce::Justification::centredRight);}
        for(double f:{20.,100.,1000.,10000.,20000.}){auto x=X(f);g.setColour(juce::Colour(0xff37404a));g.drawVerticalLine(static_cast<int>(x),inner.getY(),inner.getBottom());g.setColour(juce::Colours::lightgrey);g.drawText(juce::String(f,0),static_cast<int>(x)-24,static_cast<int>(inner.getBottom()),48,16,juce::Justification::centred);}
        juce::Path p;bool first=true;for(auto& q:points){if(first){p.startNewSubPath(X(q.hz),Y(q.db));first=false;}else p.lineTo(X(q.hz),Y(q.db));}g.setColour(juce::Colour(0xff55d6b7));g.strokePath(p,juce::PathStrokeType(1.4f));
    }
    void resized()override{
        auto r=getLocalBounds().reduced(14);title.setBounds(r.removeFromTop(28));warning.setBounds(r.removeFromTop(62));selector->setBounds(r.removeFromTop(235));
        auto labels=r.removeFromTop(22),controls=r.removeFromTop(30);
        int n=4;for(auto* l:{&levelLabel,&outputLabel,&inputLabel,&signalLabel})l->setBounds(labels.removeFromLeft(labels.getWidth()/n--));
        n=4;for(auto* c:{&level,&output,&input,&signal})c->setBounds(controls.removeFromLeft(controls.getWidth()/n--).reduced(2));
        armed.setBounds(r.removeFromTop(26));auto actions=r.removeFromTop(32);n=4;
        for(auto* b:{&calibrate,&capture,&stop,&exportData})b->setBounds(actions.removeFromLeft(actions.getWidth()/n--).reduced(2));
        status.setBounds(r.removeFromBottom(55));
    }
};
class HardwareWindow final:public juce::DocumentWindow {
public:
    HardwareWindow():DocumentWindow("OpenPluginAnalyzer - Hardware",juce::Colour(0xff14171c),closeButton){
        setUsingNativeTitleBar(true);setContentOwned(new HardwareView(),true);setResizable(true,true);setResizeLimits(760,650,2400,1600);centreWithSize(920,780);setVisible(true);
    }
    void closeButtonPressed()override{
        if(auto* v=dynamic_cast<HardwareView*>(getContentComponent()))v->shutdown();
        setVisible(false);
    }
};
}
