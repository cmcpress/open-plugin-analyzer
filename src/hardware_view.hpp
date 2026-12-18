// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/hardware_capture.hpp"
#include "opa/hardware_batch.hpp"
#include "opa/hardware_null.hpp"
#include "opa/hardware_deep.hpp"
#include "opa/hardware_sweep.hpp"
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
    std::vector<double> right;
    std::atomic<std::size_t> position{0};
    // 0 active, 1 completed, 2 clipped, 3 interrupted
    std::atomic<int> state{3};
    void configure(HardwareStimulus s,int out,int in,std::vector<double> r={}){
        stimulus=std::move(s);output=out;inputs=in;right=std::move(r);if(!right.empty()&&right.size()!=stimulus.samples.size())throw std::invalid_argument("Unequal hardware output lengths");
        for(int c=0;c<2;++c)captured[c].assign(c<in?stimulus.samples.size():0,0.);
        position.store(0);state.store(0);
    }
    void audioDeviceAboutToStart(juce::AudioIODevice* d)override{
        if(!d||std::abs(d->getCurrentSampleRate()-stimulus.rate)>.01||
           d->getActiveOutputChannels().countNumberOfSetBits()<(right.empty()?output+1:2)||
           d->getActiveInputChannels().countNumberOfSetBits()<inputs)state.store(3);
    }
    void audioDeviceStopped()override{int active=0;state.compare_exchange_strong(active,3);}
    void audioDeviceError(const juce::String&)override{int active=0;state.compare_exchange_strong(active,3);}
    void audioDeviceIOCallbackWithContext(const float* const* in,int ni,float* const* out,int no,int count,const juce::AudioIODeviceCallbackContext&)override{
        for(int c=0;c<no;++c)if(out[c])std::fill_n(out[c],count,0.f);
        if(state.load()!=0||count<=0)return;
        float* target=nullptr;float* second=nullptr;int j=0;
        for(int c=0;c<no;++c)if(out[c]){if(j==output)target=out[c];if(j==1)second=out[c];++j;}
        const float* source[2]={};j=0;
        for(int c=0;c<ni&&j<inputs;++c)if(in[c])source[j++]=in[c];
        if(!target||(!right.empty()&&!second)||j<inputs){state.store(3);return;}
        auto offset=position.load();auto n=std::min<std::size_t>(count,stimulus.samples.size()-offset);
        for(int c=0;c<inputs;++c)for(std::size_t i=0;i<n;++i){
            auto v=source[c][i];if(!std::isfinite(v)||std::abs(v)>=.999f){state.store(2);return;}
            captured[c][offset+i]=v;
        }
        for(std::size_t i=0;i<n;++i){target[i]=static_cast<float>(stimulus.samples[offset+i]);if(!right.empty())second[i]=static_cast<float>(right[offset+i]);}
        position.store(offset+n);
        if(offset+n==stimulus.samples.size())state.store(1);
    }
};
// Settings only: no device test tone, no graph, no scrolling selector.
class HardwareView final:public juce::Component,private juce::Timer {
    juce::LookAndFeel_V4 theme;
    juce::AudioDeviceManager devices;
    juce::ComboBox driver,deviceOut,deviceIn,deviceRate,deviceBlock,output,input,outputR,inputR,level;
    juce::ToggleButton stereoRoute{"Stereo route"};
    juce::Label rightRouteLabel;
    juce::Label title,warning,status,calibrationInfo,driverLabel,deviceLabel,clockLabel,routeLabel,levelLabel;
    juce::TextButton openDevice{"Open device"},applyRoute{"Apply routing"},driverPanel{"Driver panel"};
    juce::TextButton calibrate{"Calibrate loopback"},referenceTone{"1 kHz reference"},stop{"Stop"};
    juce::TextButton saveCalibration{"Save cal"},loadCalibration{"Load cal"},setVoltage{"Set Vrms ref"};
    juce::TextEditor voltageEntry;
    juce::ToggleButton armed{"Checked routing, levels, monitoring and phantom power"},directReference{"Direct cable confirmed"};
    HardwareRecorder recorder;
    bool running=false,dirty=true,lastMain=false,voltageRun=false,calibrationRun=false,voltageCaptured=false;
    juce::String baselineRoute,captureRoute;
    std::optional<HardwareCalibration> baseline,detected,baselineR;
    ResponseResult baselineResponseR{};
    std::optional<HardwareStimulus> stereoCalStimulus;
    std::optional<HardwareVoltageReference> voltageReference;
    ResponseResult baselineResponse{},response{},corrected{};
    int baselineLevel=-36,captureLevel=-36;
    double startTime=0;
    std::optional<ProbeSettings> mainSettings;
    bool mainLinear=false,nullStereo=false;
    std::unique_ptr<HardwareSweepTask> sweepTask;
    std::function<void(juce::String)> sweepProgress;
    bool sweepCancelled=false;
    std::size_t nullDelay=0;
    std::function<void(bool,NullAudio,juce::String)> nullCompletion;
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
        output.clear(juce::dontSendNotification);input.clear(juce::dontSendNotification);outputR.clear(juce::dontSendNotification);inputR.clear(juce::dontSendNotification);deviceRate.clear(juce::dontSendNotification);deviceBlock.clear(juce::dontSendNotification);
        if(!dev)return;
        auto outs=dev->getOutputChannelNames(),ins=dev->getInputChannelNames();
        for(int i=0;i<outs.size();++i){output.addItem(outs[i],i+1);outputR.addItem(outs[i],i+1);}for(int i=0;i<ins.size();++i){input.addItem(ins[i],i+1);inputR.addItem(ins[i],i+1);}
        output.setSelectedId(std::max(0,dev->getActiveOutputChannels().findNextSetBit(0))+1,juce::dontSendNotification);
        input.setSelectedId(std::max(0,dev->getActiveInputChannels().findNextSetBit(0))+1,juce::dontSendNotification);
        auto ro=dev->getActiveOutputChannels().findNextSetBit(output.getSelectedId()),ri=dev->getActiveInputChannels().findNextSetBit(input.getSelectedId());
        outputR.setSelectedId(ro>=0?ro+1:output.getSelectedId()<outs.size()?output.getSelectedId()+1:0,juce::dontSendNotification);inputR.setSelectedId(ri>=0?ri+1:input.getSelectedId()<ins.size()?input.getSelectedId()+1:0,juce::dontSendNotification);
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
        setup.inputChannels.setBit(input.getSelectedId()-1);setup.outputChannels.setBit(output.getSelectedId()-1);
        if(stereoRoute.getToggleState()){if(inputR.getSelectedId()<=input.getSelectedId()||outputR.getSelectedId()<=output.getSelectedId()){setStatus("Select distinct right channels above left channel numbers");refresh();return;}setup.inputChannels.setBit(inputR.getSelectedId()-1);setup.outputChannels.setBit(outputR.getSelectedId()-1);}setup.sampleRate=deviceRate.getSelectedId();setup.bufferSize=deviceBlock.getSelectedId();
        auto err=devices.setAudioDeviceSetup(setup,true);dirty=err.isNotEmpty();auto* actual=devices.getCurrentAudioDevice();
        if(!actual||actual->getActiveInputChannels()!=setup.inputChannels||actual->getActiveOutputChannels()!=setup.outputChannels||std::abs(actual->getCurrentSampleRate()-setup.sampleRate)>.01||actual->getCurrentBufferSizeSamples()!=setup.bufferSize)dirty=true;
        populateRoutes();if(!dirty&&!routeReady())dirty=true;
        setStatus(err.isNotEmpty()?err:dirty?"Selected route unavailable":stereoRoute.getToggleState()?"Connect L output directly to L input and R output to R input. Arm and calibrate both.":"Routing applied. Connect direct cable and calibrate.");refresh();
    }
    bool routeReady()const{
        auto* dev=devices.getCurrentAudioDevice();if(dirty||!dev||input.getSelectedId()<1||output.getSelectedId()<1)return false;
        juce::BigInteger in,out;in.setBit(input.getSelectedId()-1);out.setBit(output.getSelectedId()-1);
        if(stereoRoute.getToggleState()){if(inputR.getSelectedId()<=input.getSelectedId()||outputR.getSelectedId()<=output.getSelectedId())return false;in.setBit(inputR.getSelectedId()-1);out.setBit(outputR.getSelectedId()-1);}
        return dev->getActiveInputChannels()==in&&dev->getActiveOutputChannels()==out&&std::abs(dev->getCurrentSampleRate()-deviceRate.getSelectedId())<.01&&dev->getCurrentBufferSizeSamples()==deviceBlock.getSelectedId();
    }
    void refresh(){
        bool ready=routeReady(),calibrated=this->calibrated();
        calibrate.setEnabled(!running&&ready&&armed.getToggleState());referenceTone.setEnabled(!running&&calibrated&&!stereoRoute.getToggleState()&&armed.getToggleState());stop.setEnabled(running);
        saveCalibration.setEnabled(!running&&calibrated);loadCalibration.setEnabled(!running&&ready);
        setVoltage.setEnabled(!running&&calibrated&&!stereoRoute.getToggleState()&&voltageCaptured&&detected&&detected->correlation>=.8&&route()==captureRoute&&directReference.getToggleState());
        for(auto* c:std::initializer_list<juce::Component*>{&driver,&deviceIn,&deviceOut,&deviceRate,&deviceBlock,&input,&output,&inputR,&outputR,&stereoRoute,&level,&armed,&directReference,&voltageEntry,&openDevice,&applyRoute})c->setEnabled(!running);
        inputR.setEnabled(!running&&stereoRoute.getToggleState());outputR.setEnabled(!running&&stereoRoute.getToggleState());
        auto* t=currentType();deviceIn.setEnabled(!running&&t&&t->hasSeparateInputsAndOutputs());
        auto* dev=devices.getCurrentAudioDevice();driverPanel.setEnabled(!running&&dev&&dev->hasControlPanel());
        calibrationInfo.setText(!ready?"Routing not applied":!baseline?"No loopback calibration":!calibrated?"Calibration route mismatch":juce::String("Calibrated | ")+juce::String(baseline->delay)+" samples | polarity "+(baseline->polarity>0?"+":"-")+" | period residual "+juce::String(baseline->repeatabilityDb,1)+" dB"+(stereoRoute.getToggleState()&&baselineR?" | R delay "+juce::String(baselineR->delay)+" samples":juce::String{})+(voltageReference?" | dBu reference set":""),juce::dontSendNotification);
    }
    void launchCapture(HardwareStimulus s,std::vector<double> right={}){
        recorder.configure(std::move(s),0,stereoRoute.getToggleState()?2:1,std::move(right));running=true;startTime=juce::Time::getMillisecondCounterHiRes();setStatus("Output active - Stop cancels");
        devices.addAudioCallback(&recorder);refresh();
    }
    void beginCalibration(bool voltage){
        if(running||!armed.getToggleState()||!routeReady()||(voltage&&(!calibrated()||stereoRoute.getToggleState())))return;
        try{
            captureRoute=route();captureLevel=level.getSelectedId()-101;lastMain=false;voltageCaptured=false;mainSettings.reset();completion={};
            calibrationRun=!voltage;voltageRun=voltage;detected.reset();
            auto s=makeHardwareStimulus(static_cast<unsigned>(spec().sampleRate),std::pow(10.,captureLevel/20.),voltage?NullSignal::sine:NullSignal::white,2,1000);
            stereoCalStimulus.reset();std::vector<double> right;
            if(!voltage){baseline.reset();baselineR.reset();voltageReference.reset();}
            if(stereoRoute.getToggleState()){stereoCalStimulus=s;auto n=s.samples.size();right.assign(n,0.);right.insert(right.end(),s.samples.begin(),s.samples.end());s.samples.resize(2*n,0.);}
            disarm();launchCapture(std::move(s),std::move(right));
        }catch(const std::exception& e){disarm();setStatus(juce::String::fromUTF8(e.what()));refresh();}
    }
    void finish(bool cancel=false){
        if(!running)return;devices.removeAudioCallback(&recorder);running=false;disarm();
        auto result=recorder.state.load();
        if(sweepTask){
            if(cancel||result!=1||!routeReady()||route()!=captureRoute){sweepTask->cancel(cancel?"Hardware sweep cancelled":result==2?"Hardware sweep stopped: input clipped":"Hardware sweep interrupted or route changed");return;}
            try{auto n=recorder.stimulus.payloadLength;HardwareSweepRequest returns;auto copy=[&](int channel,std::size_t delay){auto data=std::span<const double>(recorder.captured[channel]);if(delay>data.size()||n>data.size()-delay)throw std::runtime_error("Incomplete hardware sweep return");auto payload=data.subspan(delay,n);return std::vector<double>(payload.begin(),payload.end());};returns.left=copy(0,calibrationDelay());if(stereoEnabled())returns.right=copy(1,rightCalibrationDelay());sweepTask->provide(std::move(returns));}catch(const std::exception& e){sweepTask->cancel(e.what());}return;
        }
        auto done=std::move(completion);auto settings=mainSettings;mainSettings.reset();auto nullDone=std::move(nullCompletion);
        auto fail=[&](juce::String reason){lastMain=false;voltageCaptured=false;setStatus(reason);refresh();if(done)done(false,{},reason);if(nullDone)nullDone(false,{},reason);};
        if(cancel||result!=1){fail(cancel?"Stopped - output silenced":result==2?"Stopped: input clipped; lower gain":"Device interrupted or routing changed");return;}
        try{
            if(!routeReady()||route()!=captureRoute)throw std::runtime_error("Audio routing changed during capture");
            auto& s=recorder.stimulus;auto& y=recorder.captured[0];
            if(nullDone){auto capture=hardwareNullReturn(s,y,recorder.captured[1],nullDelay,nullStereo);setStatus("Hardware null pass complete");refresh();nullDone(true,std::move(capture),"Hardware null pass complete");return;}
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
                    if(stereoEnabled()){auto rs=std::span<const double>(recorder.right).first(s.payloadLength);auto ry=std::span<const double>(recorder.captured[1]).subspan(baselineR->delay,s.payloadLength);HardwareBatch replay(settings->spec,sent,returned,rs,ry);emitMeasurement(replay,false,*settings,out);replay.verify();}
                    else{HardwareBatch replay(settings->spec,sent,returned);emitMeasurement(replay,false,*settings,out);replay.verify();}
                }
                auto wire=out.str();if(wire.size()>32*1024*1024)throw std::runtime_error("Measurement data exceeds display limit");
                lastMain=true;setStatus("Hardware measurement complete");refresh();if(done)done(true,juce::String::fromUTF8(wire.c_str()),"Hardware measurement complete");return;
            }
            if(calibrationRun&&stereoCalStimulus){auto& original=*stereoCalStimulus;auto n=original.samples.size();auto left=std::span<const double>(y).first(n);auto right=std::span<const double>(recorder.captured[1]).subspan(n,n);auto l=estimateHardwareLoopback(original,left),r=estimateHardwareLoopback(original,right);auto lr=hardwareResponse(original,left,l.delay),rr=hardwareResponse(original,right,r.delay);if(lr.points.size()<10||rr.points.size()<10)throw std::runtime_error("Insufficient stereo calibration response");baseline=l;baselineR=r;baselineResponse=std::move(lr);baselineResponseR=std::move(rr);baselineRoute=captureRoute;baselineLevel=captureLevel;stereoCalStimulus.reset();setStatus("Stereo calibration complete | L "+juce::String(l.delay)+" samples | R "+juce::String(r.delay)+" samples | correlation "+juce::String(l.correlation,3)+" / "+juce::String(r.correlation,3)+(l.repeatabilityDb>-30||r.repeatabilityDb>-30?" | check repeatability":""));refresh();return;}
            auto c=estimateHardwareLoopback(s,y);detected=c;
            if(calibrationRun){
                auto r=hardwareResponse(s,y,c.delay);if(r.points.size()<10)throw std::runtime_error("Insufficient calibration response");
                baseline=c;baselineR.reset();baselineResponseR={};baselineResponse=std::move(r);baselineRoute=captureRoute;baselineLevel=captureLevel;voltageReference.reset();
                setStatus("Loopback saved | correlation "+juce::String(c.correlation,3)+" | gain "+juce::String(c.gainDb,2)+" dB | silence "+juce::String(c.noiseDbfs,1)+" dBFS"+(c.repeatabilityDb>-30?" | check repeatability":""));
            }else if(voltageRun){voltageCaptured=true;setStatus("Reference captured. Enter measured Vrms and confirm direct cable.");}
            refresh();
        }catch(const std::exception& e){fail(juce::String::fromUTF8(e.what()));}
    }
    void timerCallback()override{
        if(running){
            if(recorder.state.load()!=0){finish();return;}
            if(juce::Time::getMillisecondCounterHiRes()-startTime>1000.*recorder.stimulus.samples.size()/recorder.stimulus.rate+10000){finish(true);return;}
            auto percent=juce::String(100.*recorder.position.load()/recorder.stimulus.samples.size(),0)+"%";
            if(sweepTask&&sweepProgress)sweepProgress("Hardware sweep: "+juce::String(static_cast<int>(sweepTask->completed()))+" captured / "+juce::String(static_cast<int>(sweepTask->total()))+" grid points | current "+percent);
            else setStatus("Output active | "+percent);
        }else if(sweepTask){
            if(auto result=sweepTask->takeResult()){auto done=std::move(completion);auto cancelled=sweepCancelled;sweepTask.reset();sweepProgress={};sweepCancelled=false;refresh();if(done){if(result->ok&&!cancelled)done(true,juce::String::fromUTF8(result->output.c_str()),"Hardware sweep complete");else done(false,{},cancelled?"Hardware sweep cancelled":juce::String::fromUTF8(result->error.c_str()));}return;}
            if(!routeReady()||route()!=captureRoute){sweepTask->cancel("Hardware routing changed during sweep");return;}
            if(auto req=sweepTask->takeRequest())try{HardwareStimulus s;s.rate=static_cast<unsigned>(spec().sampleRate);s.payloadLength=req->left.size();s.samples=std::move(req->left);s.samples.resize(s.samples.size()+std::max(calibrationDelay(),rightCalibrationDelay())+static_cast<std::size_t>(s.rate/4),0.);if(stereoEnabled())req->right.resize(s.samples.size(),0.);launchCapture(std::move(s),std::move(req->right));}catch(const std::exception& e){sweepTask->cancel(e.what());}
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
            try{if(saveProfile){if(!self->calibrated())throw std::runtime_error("Calibration route changed");if(!file.hasFileExtension("opa-cal"))file=file.withFileExtension("opa-cal");HardwareProfile p{self->baselineRoute.toStdString(),static_cast<unsigned>(self->spec().sampleRate),self->baselineLevel,*self->baseline,self->baselineResponse,self->voltageReference};std::ostringstream out;writeHardwareProfile(out,p);if(self->stereoEnabled()){HardwareProfile right=p;right.calibration=*self->baselineR;right.response=self->baselineResponseR;right.voltage.reset();out<<"OPA-RIGHT-ROUTE\n";writeHardwareProfile(out,right);}if(!file.replaceWithText(juce::String::fromUTF8(out.str().c_str())))throw std::runtime_error("Cannot save calibration");self->setStatus("Calibration saved");}
            else{if(file.getSize()<=0||file.getSize()>32*1024*1024)throw std::runtime_error("Invalid calibration file size");auto raw=file.loadFileAsString().toStdString();auto split=raw.find("OPA-RIGHT-ROUTE");std::istringstream in(raw.substr(0,split));auto p=readHardwareProfile(in);std::optional<HardwareProfile> right;if(split!=std::string::npos){auto newline=raw.find('\n',split);if(newline==std::string::npos)throw std::runtime_error("Truncated stereo profile");std::istringstream ri(raw.substr(newline+1));right=readHardwareProfile(ri);}if(self->route().toStdString()!=p.route||self->spec().sampleRate!=p.rate||self->stereoRoute.getToggleState()!=right.has_value()||(right&&(right->route!=p.route||right->rate!=p.rate||right->peakDbfs!=p.peakDbfs)))throw std::runtime_error("Calibration route mismatch");self->baselineR=right?std::optional<HardwareCalibration>(right->calibration):std::nullopt;self->baselineResponseR=right?std::move(right->response):ResponseResult{};self->baseline=p.calibration;self->baselineResponse=std::move(p.response);self->baselineLevel=p.peakDbfs;self->baselineRoute=juce::String::fromUTF8(p.route.c_str());self->voltageReference=p.voltage;self->disarm();self->lastMain=false;self->voltageCaptured=false;self->setStatus("Calibration restored - verify physical routing and gains");}self->refresh();}catch(const std::exception& e){self->setStatus(juce::String(e.what()));}
        });
    }
public:
    HardwareView(){
        theme.setColour(juce::ResizableWindow::backgroundColourId,juce::Colour(0xff14171c));setLookAndFeel(&theme);
        title.setText("HARDWARE SETTINGS",juce::dontSendNotification);title.setFont(juce::FontOptions(19.f));
        warning.setText("Line-level only. Disconnect speakers/headphones. Turn down gains; disable direct/DAW monitoring and phantom power. Never connect a power-amplifier output.",juce::dontSendNotification);
        warning.setColour(juce::Label::textColourId,juce::Colour(0xffffc67a));
        for(auto* c:std::initializer_list<juce::Component*>{&title,&warning,&status,&calibrationInfo,&driverLabel,&deviceLabel,&clockLabel,&routeLabel,&rightRouteLabel,&levelLabel,&driver,&deviceOut,&deviceIn,&deviceRate,&deviceBlock,&output,&input,&outputR,&inputR,&stereoRoute,&level,&openDevice,&applyRoute,&driverPanel,&calibrate,&referenceTone,&stop,&saveCalibration,&loadCalibration,&setVoltage,&voltageEntry,&armed,&directReference})addAndMakeVisible(c);
        driverLabel.setText("Driver",juce::dontSendNotification);deviceLabel.setText("Send / return device",juce::dontSendNotification);clockLabel.setText("Rate / buffer",juce::dontSendNotification);routeLabel.setText("L send / return",juce::dontSendNotification);rightRouteLabel.setText("R send / return",juce::dontSendNotification);levelLabel.setText("Cal. peak",juce::dontSendNotification);
        auto err=devices.initialise(2,2,nullptr,true);
        juce::StringArray names;for(auto* t:devices.getAvailableDeviceTypes())names.add(t->getTypeName());fill(driver,names,devices.getCurrentAudioDeviceType());
        populateDevices();populateRoutes();
        driver.setTextWhenNothingSelected("Audio driver");deviceOut.setTextWhenNothingSelected("Output device");deviceIn.setTextWhenNothingSelected("Input device");
        deviceRate.setTextWhenNothingSelected("Sample rate");deviceBlock.setTextWhenNothingSelected("Buffer");output.setTextWhenNothingSelected("Send channel");input.setTextWhenNothingSelected("Return channel");
        for(int db:{-60,-48,-36,-30,-24,-18,-12})level.addItem(juce::String(db)+" dBFS",db+101);level.setSelectedId(65,juce::dontSendNotification);
        voltageEntry.setTextToShowWhenEmpty("Measured Vrms",juce::Colours::grey);
        driver.onChange=[this]{if(running)return;disarm();dirty=true;lastMain=false;voltageCaptured=false;devices.setCurrentAudioDeviceType(driver.getText(),true);populateDevices();populateRoutes();setStatus("Select device and Open device");refresh();};
        deviceOut.onChange=[this]{if(auto* t=currentType();t&&!t->hasSeparateInputsAndOutputs())deviceIn.setSelectedId(deviceOut.getSelectedId(),juce::dontSendNotification);changed();};
        deviceIn.onChange=deviceRate.onChange=deviceBlock.onChange=output.onChange=input.onChange=outputR.onChange=inputR.onChange=[this]{changed();};stereoRoute.onClick=[this]{changed();};
        level.onChange=[this]{disarm();refresh();};armed.onClick=directReference.onClick=[this]{refresh();};
        openDevice.onClick=[this]{openSelectedDevice();};applyRoute.onClick=[this]{applySelectedRoute();};
        driverPanel.onClick=[this]{if(auto* dev=devices.getCurrentAudioDevice();dev&&!running){disarm();dirty=true;lastMain=false;voltageCaptured=false;dev->showControlPanel();populateRoutes();setStatus("Verify and apply routing after driver changes");refresh();}};
        calibrate.onClick=[this]{beginCalibration(false);};referenceTone.onClick=[this]{beginCalibration(true);};stop.onClick=[this]{finish(true);};
        saveCalibration.onClick=[this]{profileFile(true);};loadCalibration.onClick=[this]{profileFile(false);};setVoltage.onClick=[this]{voltageCalibrate();};
        setStatus(err.isEmpty()?"Choose driver/device, then apply routing. Calibration uses a direct cable.":err);refresh();startTimer(100);
    }
    ~HardwareView()override{stopTimer();completion={};nullCompletion={};sweepProgress={};if(sweepTask)sweepTask->cancel("Application closing");if(running)finish(true);sweepTask.reset();chooser.reset();devices.closeAudioDevice();setLookAndFeel(nullptr);}
    void closeSettings(){if(running&&!mainSettings&&!nullCompletion)finish(true);disarm();refresh();}
    bool isRunning()const{return running||bool(sweepTask);}
    bool stereoEnabled()const{return routeReady()&&stereoRoute.getToggleState();}
    bool calibrated()const{return routeReady()&&baseline&&(!stereoRoute.getToggleState()||baselineR)&&route()==baselineRoute;}
    bool canMeasure()const{return !isRunning()&&calibrated();}
    bool hasRaw()const{return lastMain&&!running;}
    ProcessSpec spec()const{auto* dev=devices.getCurrentAudioDevice();return dev?ProcessSpec{dev->getCurrentSampleRate(),static_cast<std::size_t>(dev->getCurrentBufferSizeSamples())}:ProcessSpec{};}
    juce::String route()const{
        auto* dev=devices.getCurrentAudioDevice();if(!dev)return {};
        auto setup=devices.getAudioDeviceSetup();return devices.getCurrentAudioDeviceType()+" | "+setup.inputDeviceName+" -> "+setup.outputDeviceName+" | "+juce::String(dev->getCurrentSampleRate(),0)+" Hz | block "+juce::String(dev->getCurrentBufferSizeSamples())+" | in "+dev->getActiveInputChannels().toString(2)+" | out "+dev->getActiveOutputChannels().toString(2)+ (stereoRoute.getToggleState()?" | selected stereo 1,2/1,2":" | selected 1/1");
    }
    std::size_t calibrationDelay()const{return baseline?baseline->delay:0;}
    std::size_t rightCalibrationDelay()const{return baselineR?baselineR->delay:0;}
    std::string deepCalibration()const{
        if(!calibrated())throw std::runtime_error("Calibrated route required");
        std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(17);
        auto put=[&](const char* side,const HardwareCalibration& c){out<<side<<"_delay="<<c.delay<<'\n'<<side<<"_gain_db="<<c.gainDb<<'\n'<<side<<"_polarity="<<c.polarity<<'\n'<<side<<"_correlation="<<c.correlation<<'\n'<<side<<"_noise_dbfs="<<c.noiseDbfs<<'\n'<<side<<"_repeatability_db="<<c.repeatabilityDb<<'\n';};
        out<<"route="<<route().toStdString()<<"\ncalibration_level_dbfs="<<baselineLevel<<'\n';put("left",*baseline);if(baselineR)put("right",*baselineR);
        if(voltageReference)out<<"input_rms_to_dbu_offset="<<voltageReference->inputOffsetDbu()<<"\noutput_rms_to_dbu_offset="<<voltageReference->outputOffsetDbu()<<'\n';
        return out.str();
    }
    HardwareDeepRaw deepRaw()const{
        if(running||recorder.state.load()!=1||!calibrated()||captureRoute!=route())throw std::runtime_error("No complete hardware raw capture");
        auto& s=recorder.stimulus;
        return {{s.rate,0,s.samples,recorder.right},{s.rate,0,recorder.captured[0],recorder.captured[1]},s.payloadStart,s.payloadLength-static_cast<std::size_t>(s.rate/4)};
    }
    void cancel(){if(sweepTask){sweepCancelled=true;sweepTask->cancel("Hardware sweep cancelled");}if(running)finish(true);}
    void startNullCapture(const NullAudio& input,std::function<void(bool,NullAudio,juce::String)> done){
        if(!canMeasure()){done(false,{},"Apply and calibrate hardware route first");return;}
        try{if(input.rate!=spec().sampleRate)throw std::runtime_error("Null sample rate does not match hardware");auto plan=makeHardwareNullPlan(input,calibrationDelay(),stereoEnabled()?rightCalibrationDelay():0,stereoEnabled());captureRoute=route();lastMain=false;voltageCaptured=false;mainSettings.reset();completion={};calibrationRun=voltageRun=false;nullStereo=!input.right.empty();nullDelay=plan.commonDelay;nullCompletion=std::move(done);disarm();launchCapture(std::move(plan.stimulus),std::move(plan.right));}
        catch(const std::exception& e){auto cb=nullCompletion?std::move(nullCompletion):std::move(done);if(running){devices.removeAudioCallback(&recorder);running=false;}refresh();if(cb)cb(false,{},juce::String::fromUTF8(e.what()));}
    }
    void startMeasurement(ProbeSettings settings,bool linear,std::function<void(bool,juce::String,juce::String)> done,std::function<void(juce::String)> progress={}){
        if(!canMeasure()){done(false,{},"Apply and calibrate the hardware route first");return;}
        try{
            if(settings.spec.sampleRate!=spec().sampleRate||settings.spec.blockSize!=spec().blockSize)throw std::runtime_error("Hardware settings changed");
            if(settings.peak>std::pow(10.,-12./20)+1e-12)throw std::runtime_error("Hardware output ceiling is -12 dBFS");
            captureRoute=route();captureLevel=static_cast<int>(std::lround(20*std::log10(settings.peak)));lastMain=false;voltageCaptured=false;response={};corrected={};detected.reset();disarm();
            if(!linear&&isHardwareSweep(settings)){mainSettings.reset();calibrationRun=voltageRun=false;sweepCancelled=false;sweepTask=std::make_unique<HardwareSweepTask>(settings,stereoEnabled());completion=std::move(done);sweepProgress=std::move(progress);if(sweepProgress)sweepProgress("Preparing bounded hardware sweep ("+juce::String(static_cast<int>(sweepTask->total()))+" grid points)");return;}
            HardwareStimulus s;std::vector<double> right;
            if(linear)s=makeHardwareStimulus(static_cast<unsigned>(settings.spec.sampleRate),settings.peak,NullSignal::white);
            else{
                HardwareBatch planner(settings.spec,stereoEnabled());HardwareDiscard discard;std::ostream sink(&discard);emitMeasurement(planner,false,settings,sink);
                s.rate=static_cast<unsigned>(settings.spec.sampleRate);s.samples=planner.takePlan();if(stereoEnabled())right=planner.takeRightPlan();s.payloadLength=s.samples.size();s.samples.resize(s.samples.size()+std::max(calibrationDelay(),rightCalibrationDelay())+static_cast<std::size_t>(settings.spec.sampleRate/4),0.);
            }
            if(stereoEnabled())right.resize(s.samples.size(),0.);mainSettings=settings;mainLinear=linear;calibrationRun=voltageRun=false;completion=std::move(done);launchCapture(std::move(s),std::move(right));
        }catch(const std::exception& e){mainSettings.reset();auto cb=completion?std::move(completion):std::move(done);if(running){devices.removeAudioCallback(&recorder);running=false;}refresh();if(cb)cb(false,{},juce::String::fromUTF8(e.what()));}
    }
    void saveRaw(std::function<void(juce::String)> done){
        if(!hasRaw()){done("No completed hardware capture to export");return;}
        chooser=std::make_unique<juce::FileChooser>("Choose folder for hardware input/output WAVs",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectDirectories,[safe=juce::Component::SafePointer<HardwareView>(this),done=std::move(done)](const juce::FileChooser& fc){auto* self=safe.getComponent();if(!self||!self->hasRaw())return;auto parent=fc.getResult();if(parent==juce::File{})return;
            try{auto folder=parent.getChildFile("OPA-hardware-"+juce::Uuid().toString());if(folder.createDirectory().failed())throw std::runtime_error("Cannot create capture folder");
                auto& s=self->recorder.stimulus;auto& y=self->recorder.captured[0];auto delay=self->calibrationDelay();
                writeFloatWav(path(folder.getChildFile("excitation.wav")),s.rate,s.samples,self->recorder.right);writeFloatWav(path(folder.getChildFile("return-raw.wav")),s.rate,y,self->recorder.captured[1]);
                auto right=self->recorder.right.empty()?std::span<const double>{}:std::span<const double>(self->recorder.right).subspan(s.payloadStart,s.payloadLength);auto ry=self->recorder.right.empty()?std::span<const double>{}:std::span<const double>(self->recorder.captured[1]).subspan(s.payloadStart+self->rightCalibrationDelay(),s.payloadLength);
                writeFloatWav(path(folder.getChildFile("payload-input.wav")),s.rate,std::span<const double>(s.samples).subspan(s.payloadStart,s.payloadLength),right);
                writeFloatWav(path(folder.getChildFile("payload-return-aligned.wav")),s.rate,std::span<const double>(y).subspan(s.payloadStart+delay,s.payloadLength),ry);
                auto writeResponse=[&](const char* name,const ResponseResult& r){if(r.points.empty())return;std::ofstream f(path(folder.getChildFile(name)));f.imbue(std::locale::classic());f<<std::setprecision(12)<<"frequency_hz,magnitude_db,wrapped_phase_deg,unwrapped_phase_deg\n";for(auto& q:r.points)f<<q.hz<<','<<q.db<<','<<q.phaseDegrees<<','<<q.unwrappedDegrees<<'\n';if(!f)throw std::runtime_error("Response CSV failed");};
                writeResponse("measured-response.csv",self->response);writeResponse("loopback-response.csv",self->baselineResponse);if(!self->recorder.right.empty())writeResponse("loopback-response-right.csv",self->baselineResponseR);writeResponse("relative-response.csv",self->corrected);
                std::ofstream meta(path(folder.getChildFile("capture.txt")));meta<<"route="<<self->captureRoute.toStdString()<<"\nsample_rate="<<s.rate<<"\npeak_dbfs="<<self->captureLevel<<"\nloopback_delay_samples="<<delay<<"\nright_loopback_delay_samples="<<self->rightCalibrationDelay()<<"\npayload_start="<<s.payloadStart<<"\npayload_length="<<s.payloadLength<<"\n";if(self->voltageReference)meta<<"input_rms_to_dbu_offset="<<self->voltageReference->inputOffsetDbu()<<"\noutput_rms_to_dbu_offset="<<self->voltageReference->outputOffsetDbu()<<"\n";if(!meta)throw std::runtime_error("Metadata write failed");done("Hardware capture exported: "+folder.getFileName());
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
        row=r.removeFromTop(32);rightRouteLabel.setBounds(row.removeFromLeft(145));stereoRoute.setBounds(row.removeFromRight(116));outputR.setBounds(row.removeFromLeft(row.getWidth()/2).reduced(2));inputR.setBounds(row.reduced(2));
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
        setResizeLimits(std::min(700,w),std::min(442,h),std::max(700,w),std::max(442,h));setBounds(area.withSizeKeepingCentre(std::min(820,w),std::min(477,h)));setVisible(true);
    }
    HardwareView& view(){return *static_cast<HardwareView*>(getContentComponent());}
    void closeButtonPressed()override{view().closeSettings();setVisible(false);if(closed_)closed_();}
};
}
