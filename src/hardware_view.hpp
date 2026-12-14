// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/hardware_capture.hpp"
#include "opa/hardware_batch.hpp"
#include "opa/probe_measurement.hpp"
#include <functional>
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>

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
        for(int c=0;c<2;++c)captured[c].assign(c<in?stimulus.samples.size():0,0.);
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
// Settings only: no device test tone, no graph, no scrolling selector.
class HardwareView final:public juce::Component,private juce::Timer {
    juce::LookAndFeel_V4 theme;
    juce::AudioDeviceManager devices;
    juce::ComboBox driver,deviceOut,deviceIn,deviceRate,deviceBlock,output,input,level;
    juce::Label title,warning,status,calibrationInfo,driverLabel,deviceLabel,clockLabel,routeLabel,levelLabel;
    juce::TextButton openDevice{"Open device"},applyRoute{"Apply routing"},driverPanel{"Driver panel"};
    juce::TextButton calibrate{"Calibrate loopback"},referenceTone{"1 kHz reference"},stop{"Stop"};
    juce::TextButton saveCalibration{"Save cal"},loadCalibration{"Load cal"},setVoltage{"Set Vrms ref"};
    juce::TextEditor voltageEntry;
    juce::ToggleButton armed{"Checked routing, levels, monitoring and phantom power"},directReference{"Direct cable confirmed"};
    HardwareRecorder recorder;
    bool running=false,dirty=true,lastMain=false,voltageRun=false,calibrationRun=false,voltageCaptured=false;
    juce::String baselineRoute,captureRoute;
    std::optional<HardwareCalibration> baseline,detected;
    std::optional<HardwareVoltageReference> voltageReference;
    ResponseResult baselineResponse{},response{},corrected{};
    int baselineLevel=-36,captureLevel=-36;
    double startTime=0;
    std::optional<ProbeSettings> mainSettings;
    bool mainLinear=false;
    std::function<void(bool,juce::String,juce::String)> completion;
    std::unique_ptr<juce::FileChooser> chooser;
    static std::filesystem::path path(const juce::File& f){return std::filesystem::u8path(f.getFullPathName().toStdString());}
    void setStatus(juce::String s){status.setText(s,juce::dontSendNotification);}
    void disarm(){armed.setToggleState(false,juce::dontSendNotification);directReference.setToggleState(false,juce::dontSendNotification);}
    void changed(){dirty=true;lastMain=false;voltageCaptured=false;disarm();refresh();}
    static void fill(juce::ComboBox& c,const juce::StringArray& names,const juce::String& selected){
        c.clear(juce::dontSendNotification);for(int i=0;i<names.size();++i)c.addItem(names[i],i+1);
        auto i=names.indexOf(selected);if(i<0&&names.size())i=0;c.setSelectedId(i+1,juce::dontSendNotification);
    }
    juce::AudioIODeviceType* currentType(){
        for(auto* t:devices.getAvailableDeviceTypes())if(t->getTypeName()==devices.getCurrentAudioDeviceType())return t;return nullptr;
    }
    void populateDevices(){
        auto* t=currentType();if(!t)return;t->scanForDevices();auto setup=devices.getAudioDeviceSetup();
        fill(deviceOut,t->getDeviceNames(false),setup.outputDeviceName);fill(deviceIn,t->getDeviceNames(true),setup.inputDeviceName);
        if(!t->hasSeparateInputsAndOutputs())deviceIn.setSelectedId(deviceOut.getSelectedId(),juce::dontSendNotification);
    }
    void populateRoutes(){
        auto* dev=devices.getCurrentAudioDevice();
        output.clear(juce::dontSendNotification);input.clear(juce::dontSendNotification);deviceRate.clear(juce::dontSendNotification);deviceBlock.clear(juce::dontSendNotification);
        if(!dev)return;
        auto outs=dev->getOutputChannelNames(),ins=dev->getInputChannelNames();
        for(int i=0;i<outs.size();++i)output.addItem(outs[i],i+1);for(int i=0;i<ins.size();++i)input.addItem(ins[i],i+1);
        output.setSelectedId(std::max(0,dev->getActiveOutputChannels().findNextSetBit(0))+1,juce::dontSendNotification);
        input.setSelectedId(std::max(0,dev->getActiveInputChannels().findNextSetBit(0))+1,juce::dontSendNotification);
        for(auto v:dev->getAvailableSampleRates()){auto i=static_cast<int>(std::llround(v));if(i>=8000&&i<=192000)deviceRate.addItem(juce::String(i)+" Hz",i);}
        for(auto v:dev->getAvailableBufferSizes())if(v>0&&v<=65536)deviceBlock.addItem(juce::String(v)+" samples",v);
        auto sr=static_cast<int>(std::llround(dev->getCurrentSampleRate())),bs=dev->getCurrentBufferSizeSamples();
        if(sr>0&&deviceRate.indexOfItemId(sr)<0)deviceRate.addItem(juce::String(sr)+" Hz",sr);
        if(bs>0&&deviceBlock.indexOfItemId(bs)<0)deviceBlock.addItem(juce::String(bs)+" samples",bs);
        deviceRate.setSelectedId(sr,juce::dontSendNotification);deviceBlock.setSelectedId(bs,juce::dontSendNotification);
    }
    void openSelectedDevice(){
        if(running)return;disarm();dirty=true;lastMain=false;voltageCaptured=false;
        auto* t=currentType();if(!t)return;
        auto setup=devices.getAudioDeviceSetup();setup.outputDeviceName=deviceOut.getText();setup.inputDeviceName=t->hasSeparateInputsAndOutputs()?deviceIn.getText():deviceOut.getText();
        setup.sampleRate=0;setup.bufferSize=0;setup.useDefaultInputChannels=true;setup.useDefaultOutputChannels=true;
        auto error=devices.setAudioDeviceSetup(setup,true);populateRoutes();setStatus(error.isEmpty()?"Device open. Select physical send/return and Apply routing.":error);refresh();
    }
    void applySelectedRoute(){
        if(running)return;disarm();dirty=true;lastMain=false;voltageCaptured=false;auto* dev=devices.getCurrentAudioDevice();
        if(!dev||output.getSelectedId()<1||input.getSelectedId()<1||deviceRate.getSelectedId()<8000||deviceBlock.getSelectedId()<1){setStatus("Open a device and select valid routing");refresh();return;}
        auto setup=devices.getAudioDeviceSetup();
        auto* t=currentType();if(!t||setup.outputDeviceName!=deviceOut.getText()||(t->hasSeparateInputsAndOutputs()&&setup.inputDeviceName!=deviceIn.getText())){setStatus("Open selected device first");refresh();return;}
        setup.useDefaultInputChannels=setup.useDefaultOutputChannels=false;setup.inputChannels.clear();setup.outputChannels.clear();
        setup.inputChannels.setBit(input.getSelectedId()-1);setup.outputChannels.setBit(output.getSelectedId()-1);setup.sampleRate=deviceRate.getSelectedId();setup.bufferSize=deviceBlock.getSelectedId();
        auto err=devices.setAudioDeviceSetup(setup,true);dirty=err.isNotEmpty();auto* actual=devices.getCurrentAudioDevice();
        if(!actual||actual->getActiveInputChannels()!=setup.inputChannels||actual->getActiveOutputChannels()!=setup.outputChannels||std::abs(actual->getCurrentSampleRate()-setup.sampleRate)>.01||actual->getCurrentBufferSizeSamples()!=setup.bufferSize)dirty=true;
        populateRoutes();if(!dirty&&!routeReady())dirty=true;
        setStatus(err.isNotEmpty()?err:dirty?"Selected route unavailable":"Routing applied. Connect direct cable and calibrate.");refresh();
    }
    bool routeReady()const{
        auto* dev=devices.getCurrentAudioDevice();return !dirty&&dev&&dev->getActiveInputChannels().countNumberOfSetBits()==1&&dev->getActiveOutputChannels().countNumberOfSetBits()==1&&dev->getActiveInputChannels().findNextSetBit(0)==input.getSelectedId()-1&&dev->getActiveOutputChannels().findNextSetBit(0)==output.getSelectedId()-1&&std::abs(dev->getCurrentSampleRate()-deviceRate.getSelectedId())<.01&&dev->getCurrentBufferSizeSamples()==deviceBlock.getSelectedId();
    }
    void refresh(){
        bool ready=routeReady(),calibrated=ready&&baseline&&route()==baselineRoute;
        calibrate.setEnabled(!running&&ready&&armed.getToggleState());referenceTone.setEnabled(!running&&calibrated&&armed.getToggleState());stop.setEnabled(running);
        saveCalibration.setEnabled(!running&&calibrated);loadCalibration.setEnabled(!running&&ready);
        setVoltage.setEnabled(!running&&calibrated&&voltageCaptured&&detected&&detected->correlation>=.8&&route()==captureRoute&&directReference.getToggleState());
        for(auto* c:std::initializer_list<juce::Component*>{&driver,&deviceIn,&deviceOut,&deviceRate,&deviceBlock,&input,&output,&level,&armed,&directReference,&voltageEntry,&openDevice,&applyRoute})c->setEnabled(!running);
        auto* t=currentType();deviceIn.setEnabled(!running&&t&&t->hasSeparateInputsAndOutputs());
        auto* dev=devices.getCurrentAudioDevice();driverPanel.setEnabled(!running&&dev&&dev->hasControlPanel());
        calibrationInfo.setText(!ready?"Routing not applied":!baseline?"No loopback calibration":!calibrated?"Calibration route mismatch":juce::String("Calibrated | ")+juce::String(baseline->delay)+" samples | polarity "+(baseline->polarity>0?"+":"-")+" | period residual "+juce::String(baseline->repeatabilityDb,1)+" dB"+(voltageReference?" | dBu reference set":""),juce::dontSendNotification);
    }
    void launchCapture(HardwareStimulus s){
        recorder.configure(std::move(s),0,1);running=true;startTime=juce::Time::getMillisecondCounterHiRes();setStatus("Output active - Stop cancels");
        devices.addAudioCallback(&recorder);refresh();
    }
    void beginCalibration(bool voltage){
        if(running||!armed.getToggleState()||!routeReady()||(voltage&&!calibrated()))return;
        try{
            captureRoute=route();captureLevel=level.getSelectedId()-101;lastMain=false;voltageCaptured=false;mainSettings.reset();completion={};
            calibrationRun=!voltage;voltageRun=voltage;detected.reset();
            auto s=makeHardwareStimulus(static_cast<unsigned>(spec().sampleRate),std::pow(10.,captureLevel/20.),voltage?NullSignal::sine:NullSignal::white,2,1000);
            disarm();launchCapture(std::move(s));
        }catch(const std::exception& e){disarm();setStatus(juce::String::fromUTF8(e.what()));refresh();}
    }
    void finish(bool cancel=false){
        if(!running)return;devices.removeAudioCallback(&recorder);running=false;disarm();
        auto result=recorder.state.load();auto done=std::move(completion);auto settings=mainSettings;mainSettings.reset();
        auto fail=[&](juce::String reason){lastMain=false;voltageCaptured=false;setStatus(reason);refresh();if(done)done(false,{},reason);};
        if(cancel||result!=1){fail(cancel?"Stopped - output silenced":result==2?"Stopped: input clipped; lower gain":"Device interrupted or routing changed");return;}
        try{
            if(!routeReady()||route()!=captureRoute)throw std::runtime_error("Audio routing changed during capture");
            auto& s=recorder.stimulus;auto& y=recorder.captured[0];
            if(settings){
                std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(12);
                if(mainLinear){
                    response=hardwareResponse(s,y,baseline->delay);corrected=relativeHardwareResponse(response,baselineResponse);
                    if(corrected.points.size()<10)throw std::runtime_error("Insufficient loopback-relative response");
                    out<<"response_version=1\nresponse_method=hardware_loopback_relative\nsample_rate="<<s.rate<<"\nlatency_samples="<<baseline->delay<<"\n";
                    // Reuse main response plot/CSV wire. Keep raw transfer in raw export.
                    for(auto& q:corrected.points)out<<"point="<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';
                    out<<"response_end=1\n";
                }else{
                    auto sent=std::span<const double>(s.samples).first(s.payloadLength);
                    auto returned=std::span<const double>(y).subspan(baseline->delay,s.payloadLength);
                    HardwareBatch replay(settings->spec,sent,returned);
                    emitMeasurement(replay,false,*settings,out);replay.verify();
                }
                auto wire=out.str();if(wire.size()>16*1024*1024)throw std::runtime_error("Measurement data exceeds display limit");
                lastMain=true;setStatus("Hardware measurement complete");refresh();if(done)done(true,juce::String::fromUTF8(wire.c_str()),"Hardware measurement complete");return;
            }
            auto c=estimateHardwareLoopback(s,y);detected=c;
            if(calibrationRun){
                auto r=hardwareResponse(s,y,c.delay);if(r.points.size()<10)throw std::runtime_error("Insufficient calibration response");
                baseline=c;baselineResponse=std::move(r);baselineRoute=captureRoute;baselineLevel=captureLevel;voltageReference.reset();
                setStatus("Loopback saved | correlation "+juce::String(c.correlation,3)+" | gain "+juce::String(c.gainDb,2)+" dB | silence "+juce::String(c.noiseDbfs,1)+" dBFS"+(c.repeatabilityDb>-30?" | check repeatability":""));
            }else if(voltageRun){voltageCaptured=true;setStatus("Reference captured. Enter measured Vrms and confirm direct cable.");}
            refresh();
        }catch(const std::exception& e){fail(juce::String::fromUTF8(e.what()));}
    }
    void timerCallback()override{
        if(running){
            if(recorder.state.load()!=0){finish();return;}
            if(juce::Time::getMillisecondCounterHiRes()-startTime>1000.*recorder.stimulus.samples.size()/recorder.stimulus.rate+10000){finish(true);return;}
            setStatus("Output active | "+juce::String(100.*recorder.position.load()/recorder.stimulus.samples.size(),0)+"%");
        }else refresh();
    }
    void voltageCalibrate(){
        if(!setVoltage.isEnabled())return;
        try{auto raw=voltageEntry.getText().trim().toStdString();std::size_t used=0;auto volts=std::stod(raw,&used);if(used!=raw.size())throw std::runtime_error("Enter measured RMS volts");
            voltageReference=hardwareVoltageReference(recorder.stimulus,recorder.captured[0],detected->delay,volts);
            directReference.setToggleState(false,juce::dontSendNotification);setStatus("0 dBFS RMS = output "+juce::String(voltageReference->outputOffsetDbu(),2)+" dBu | input "+juce::String(voltageReference->inputOffsetDbu(),2)+" dBu. Keep gains unchanged.");refresh();
        }catch(const std::exception& e){setStatus(juce::String(e.what()));}
    }
    void profileFile(bool saveProfile){
        if(running||!routeReady()||(saveProfile&&!calibrated()))return;
        chooser=std::make_unique<juce::FileChooser>(saveProfile?"Save calibration":"Load calibration",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("loopback.opa-cal"),"*.opa-cal");
        chooser->launchAsync((saveProfile?juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::warnAboutOverwriting:juce::FileBrowserComponent::openMode)|juce::FileBrowserComponent::canSelectFiles,[safe=juce::Component::SafePointer<HardwareView>(this),saveProfile](const juce::FileChooser& fc){auto* self=safe.getComponent();if(!self||self->running||!self->routeReady())return;auto file=fc.getResult();if(file==juce::File{})return;
            try{if(saveProfile){if(!self->calibrated())throw std::runtime_error("Calibration route changed");if(!file.hasFileExtension("opa-cal"))file=file.withFileExtension("opa-cal");HardwareProfile p{self->baselineRoute.toStdString(),static_cast<unsigned>(self->spec().sampleRate),self->baselineLevel,*self->baseline,self->baselineResponse,self->voltageReference};std::ostringstream out;writeHardwareProfile(out,p);if(!file.replaceWithText(juce::String::fromUTF8(out.str().c_str())))throw std::runtime_error("Cannot save calibration");self->setStatus("Calibration saved");}
            else{if(file.getSize()<=0||file.getSize()>32*1024*1024)throw std::runtime_error("Invalid calibration file size");std::istringstream in(file.loadFileAsString().toStdString());auto p=readHardwareProfile(in);if(self->route().toStdString()!=p.route||self->spec().sampleRate!=p.rate)throw std::runtime_error("Calibration route mismatch");self->baseline=p.calibration;self->baselineResponse=std::move(p.response);self->baselineLevel=p.peakDbfs;self->baselineRoute=juce::String::fromUTF8(p.route.c_str());self->voltageReference=p.voltage;self->disarm();self->lastMain=false;self->voltageCaptured=false;self->setStatus("Calibration restored - verify physical routing and gains");}self->refresh();}catch(const std::exception& e){self->setStatus(juce::String(e.what()));}
        });
    }
public:
    HardwareView(){
        theme.setColour(juce::ResizableWindow::backgroundColourId,juce::Colour(0xff14171c));setLookAndFeel(&theme);
        title.setText("HARDWARE SETTINGS",juce::dontSendNotification);title.setFont(juce::FontOptions(19.f));
        warning.setText("Line-level only. Disconnect speakers/headphones. Turn down gains; disable direct/DAW monitoring and phantom power. Never connect a power-amplifier output.",juce::dontSendNotification);
        warning.setColour(juce::Label::textColourId,juce::Colour(0xffffc67a));
        for(auto* c:std::initializer_list<juce::Component*>{&title,&warning,&status,&calibrationInfo,&driverLabel,&deviceLabel,&clockLabel,&routeLabel,&levelLabel,&driver,&deviceOut,&deviceIn,&deviceRate,&deviceBlock,&output,&input,&level,&openDevice,&applyRoute,&driverPanel,&calibrate,&referenceTone,&stop,&saveCalibration,&loadCalibration,&setVoltage,&voltageEntry,&armed,&directReference})addAndMakeVisible(c);
        driverLabel.setText("Driver",juce::dontSendNotification);deviceLabel.setText("Send / return device",juce::dontSendNotification);clockLabel.setText("Rate / buffer",juce::dontSendNotification);routeLabel.setText("Send / return channel",juce::dontSendNotification);levelLabel.setText("Cal. peak",juce::dontSendNotification);
        auto err=devices.initialise(2,2,nullptr,true);
        juce::StringArray names;for(auto* t:devices.getAvailableDeviceTypes())names.add(t->getTypeName());fill(driver,names,devices.getCurrentAudioDeviceType());
        populateDevices();populateRoutes();
        driver.setTextWhenNothingSelected("Audio driver");deviceOut.setTextWhenNothingSelected("Output device");deviceIn.setTextWhenNothingSelected("Input device");
        deviceRate.setTextWhenNothingSelected("Sample rate");deviceBlock.setTextWhenNothingSelected("Buffer");output.setTextWhenNothingSelected("Send channel");input.setTextWhenNothingSelected("Return channel");
        for(int db:{-60,-48,-36,-30,-24,-18,-12})level.addItem(juce::String(db)+" dBFS",db+101);level.setSelectedId(65,juce::dontSendNotification);
        voltageEntry.setTextToShowWhenEmpty("Measured Vrms",juce::Colours::grey);
        driver.onChange=[this]{if(running)return;disarm();dirty=true;devices.setCurrentAudioDeviceType(driver.getText(),true);populateDevices();populateRoutes();setStatus("Select device and Open device");refresh();};
        deviceOut.onChange=[this]{if(auto* t=currentType();t&&!t->hasSeparateInputsAndOutputs())deviceIn.setSelectedId(deviceOut.getSelectedId(),juce::dontSendNotification);changed();};
        deviceIn.onChange=deviceRate.onChange=deviceBlock.onChange=output.onChange=input.onChange=[this]{changed();};
        level.onChange=[this]{disarm();refresh();};armed.onClick=directReference.onClick=[this]{refresh();};
        openDevice.onClick=[this]{openSelectedDevice();};applyRoute.onClick=[this]{applySelectedRoute();};
        driverPanel.onClick=[this]{if(auto* dev=devices.getCurrentAudioDevice();dev&&!running){disarm();dirty=true;dev->showControlPanel();populateRoutes();setStatus("Verify and apply routing after driver changes");refresh();}};
        calibrate.onClick=[this]{beginCalibration(false);};referenceTone.onClick=[this]{beginCalibration(true);};stop.onClick=[this]{finish(true);};
        saveCalibration.onClick=[this]{profileFile(true);};loadCalibration.onClick=[this]{profileFile(false);};setVoltage.onClick=[this]{voltageCalibrate();};
        setStatus(err.isEmpty()?"Choose driver/device, then apply routing. Calibration uses a direct cable.":err);refresh();startTimer(100);
    }
    ~HardwareView()override{stopTimer();completion={};if(running)finish(true);chooser.reset();devices.closeAudioDevice();setLookAndFeel(nullptr);}
    void closeSettings(){if(running&&!mainSettings)finish(true);disarm();refresh();}
    bool isRunning()const{return running;}
    bool calibrated()const{return routeReady()&&baseline&&route()==baselineRoute;}
    bool canMeasure()const{return !running&&calibrated();}
    bool hasRaw()const{return lastMain&&!running;}
    ProcessSpec spec()const{auto* dev=devices.getCurrentAudioDevice();return dev?ProcessSpec{dev->getCurrentSampleRate(),static_cast<std::size_t>(dev->getCurrentBufferSizeSamples())}:ProcessSpec{};}
    juce::String route()const{
        auto* dev=devices.getCurrentAudioDevice();if(!dev)return {};
        auto setup=devices.getAudioDeviceSetup();return devices.getCurrentAudioDeviceType()+" | "+setup.inputDeviceName+" -> "+setup.outputDeviceName+" | "+juce::String(dev->getCurrentSampleRate(),0)+" Hz | block "+juce::String(dev->getCurrentBufferSizeSamples())+" | in "+dev->getActiveInputChannels().toString(2)+" | out "+dev->getActiveOutputChannels().toString(2)+" | selected 1/1";
    }
    std::size_t calibrationDelay()const{return baseline?baseline->delay:0;}
    void cancel(){if(running)finish(true);}
    void startMeasurement(ProbeSettings settings,bool linear,std::function<void(bool,juce::String,juce::String)> done){
        if(!canMeasure()){done(false,{},"Apply and calibrate the hardware route first");return;}
        try{
            if(settings.spec.sampleRate!=spec().sampleRate||settings.spec.blockSize!=spec().blockSize)throw std::runtime_error("Hardware settings changed");
            if(settings.peak>std::pow(10.,-12./20)+1e-12)throw std::runtime_error("Hardware output ceiling is -12 dBFS");
            captureRoute=route();captureLevel=static_cast<int>(std::lround(20*std::log10(settings.peak)));lastMain=false;voltageCaptured=false;response={};corrected={};detected.reset();disarm();
            HardwareStimulus s;
            if(linear)s=makeHardwareStimulus(static_cast<unsigned>(settings.spec.sampleRate),settings.peak,NullSignal::white);
            else{
                HardwareBatch planner(settings.spec);HardwareDiscard discard;std::ostream sink(&discard);emitMeasurement(planner,false,settings,sink);
                s.rate=static_cast<unsigned>(settings.spec.sampleRate);s.samples=planner.takePlan();s.payloadLength=s.samples.size();s.samples.resize(s.samples.size()+baseline->delay+static_cast<std::size_t>(settings.spec.sampleRate/4),0.);
            }
            mainSettings=settings;mainLinear=linear;calibrationRun=voltageRun=false;completion=std::move(done);launchCapture(std::move(s));
        }catch(const std::exception& e){mainSettings.reset();auto cb=completion?std::move(completion):std::move(done);if(running){devices.removeAudioCallback(&recorder);running=false;}refresh();if(cb)cb(false,{},juce::String::fromUTF8(e.what()));}
    }
    void saveRaw(std::function<void(juce::String)> done){
        if(!hasRaw()){done("No completed hardware capture to export");return;}
        chooser=std::make_unique<juce::FileChooser>("Choose folder for hardware input/output WAVs",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectDirectories,[safe=juce::Component::SafePointer<HardwareView>(this),done=std::move(done)](const juce::FileChooser& fc){auto* self=safe.getComponent();if(!self||!self->hasRaw())return;auto parent=fc.getResult();if(parent==juce::File{})return;
            try{auto folder=parent.getChildFile("OPA-hardware-"+juce::Uuid().toString());if(folder.createDirectory().failed())throw std::runtime_error("Cannot create capture folder");
                auto& s=self->recorder.stimulus;auto& y=self->recorder.captured[0];auto delay=self->calibrationDelay();
                writeFloatWav(path(folder.getChildFile("excitation.wav")),s.rate,s.samples);writeFloatWav(path(folder.getChildFile("return-raw.wav")),s.rate,y);
                writeFloatWav(path(folder.getChildFile("payload-input.wav")),s.rate,std::span<const double>(s.samples).subspan(s.payloadStart,s.payloadLength));
                writeFloatWav(path(folder.getChildFile("payload-return-aligned.wav")),s.rate,std::span<const double>(y).subspan(s.payloadStart+delay,s.payloadLength));
                auto writeResponse=[&](const char* name,const ResponseResult& r){if(r.points.empty())return;std::ofstream f(path(folder.getChildFile(name)));f.imbue(std::locale::classic());f<<std::setprecision(12)<<"frequency_hz,magnitude_db,wrapped_phase_deg,unwrapped_phase_deg\n";for(auto& q:r.points)f<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';if(!f)throw std::runtime_error("Response CSV failed");};
                writeResponse("measured-response.csv",self->response);writeResponse("loopback-response.csv",self->baselineResponse);writeResponse("relative-response.csv",self->corrected);
                std::ofstream meta(path(folder.getChildFile("capture.txt")));meta<<"route="<<self->captureRoute.toStdString()<<"\nsample_rate="<<s.rate<<"\npeak_dbfs="<<self->captureLevel<<"\nloopback_delay_samples="<<delay<<"\npayload_start="<<s.payloadStart<<"\npayload_length="<<s.payloadLength<<"\n";if(self->voltageReference)meta<<"input_rms_to_dbu_offset="<<self->voltageReference->inputOffsetDbu()<<"\noutput_rms_to_dbu_offset="<<self->voltageReference->outputOffsetDbu()<<"\n";if(!meta)throw std::runtime_error("Metadata write failed");done("Hardware capture exported: "+folder.getFileName());
            }catch(const std::exception& e){done(juce::String::fromUTF8(e.what()));}
        });
    }
    void paint(juce::Graphics& g)override{g.fillAll(juce::Colour(0xff14171c));}
    void resized()override{
        auto r=getLocalBounds().reduced(12);title.setBounds(r.removeFromTop(28));warning.setBounds(r.removeFromTop(47));
        auto row=r.removeFromTop(32);driverLabel.setBounds(row.removeFromLeft(145));driver.setBounds(row.removeFromLeft(row.getWidth()*2/3).reduced(2));driverPanel.setBounds(row.reduced(2));
        row=r.removeFromTop(32);deviceLabel.setBounds(row.removeFromLeft(145));openDevice.setBounds(row.removeFromRight(116).reduced(2));deviceOut.setBounds(row.removeFromLeft(row.getWidth()/2).reduced(2));deviceIn.setBounds(row.reduced(2));
        row=r.removeFromTop(32);clockLabel.setBounds(row.removeFromLeft(145));deviceRate.setBounds(row.removeFromLeft(row.getWidth()/2).reduced(2));deviceBlock.setBounds(row.reduced(2));
        row=r.removeFromTop(32);routeLabel.setBounds(row.removeFromLeft(145));applyRoute.setBounds(row.removeFromRight(116).reduced(2));output.setBounds(row.removeFromLeft(row.getWidth()/2).reduced(2));input.setBounds(row.reduced(2));
        r.removeFromTop(6);row=r.removeFromTop(28);levelLabel.setBounds(row.removeFromLeft(85));level.setBounds(row.removeFromLeft(110).reduced(2));armed.setBounds(row.reduced(2));
        row=r.removeFromTop(32);int n=5;for(auto* b:{&calibrate,&referenceTone,&stop,&saveCalibration,&loadCalibration})b->setBounds(row.removeFromLeft(row.getWidth()/n--).reduced(2));
        row=r.removeFromTop(32);voltageEntry.setBounds(row.removeFromLeft(130).reduced(2));setVoltage.setBounds(row.removeFromRight(120).reduced(2));directReference.setBounds(row.reduced(2));
        calibrationInfo.setBounds(r.removeFromTop(26));status.setBounds(r);
    }
};
class HardwareWindow final:public juce::DocumentWindow {
    std::function<void()> closed_;
public:
    explicit HardwareWindow(std::function<void()> closed):DocumentWindow("OpenPluginAnalyzer - Hardware settings",juce::Colour(0xff14171c),closeButton),closed_(std::move(closed)){
        setUsingNativeTitleBar(true);setContentOwned(new HardwareView(),false);setResizable(true,false);
        auto* display=juce::Desktop::getInstance().getDisplays().getDisplayForPoint(juce::Desktop::getMousePosition());if(!display)display=juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        auto area=display?display->userArea:juce::Rectangle<int>(0,0,1024,700);
        auto w=std::max(1,area.getWidth()-32),h=std::max(1,area.getHeight()-60);
        setResizeLimits(std::min(700,w),std::min(410,h),std::max(700,w),std::max(410,h));setBounds(area.withSizeKeepingCentre(std::min(820,w),std::min(445,h)));setVisible(true);
    }
    HardwareView& view(){return *static_cast<HardwareView*>(getContentComponent());}
    void closeButtonPressed()override{view().closeSettings();setVisible(false);if(closed_)closed_();}
};
}
