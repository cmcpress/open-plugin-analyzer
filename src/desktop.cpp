// SPDX-License-Identifier: AGPL-3.0-only
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_core/juce_core.h>
#include <cmath>
#include <map>
#include <set>
#include <optional>
#include "opa/measurement_csv.hpp"
#include "opa/deep_matrix.hpp"
#include "deep_inspector_view.hpp"
#include <array>
#include <limits>
#include "opa/mailbox.hpp"
#include "opa/null_test.hpp"
#include "hardware_view.hpp"
#include "spectrogram_view.hpp"
#include "distortion_map_view.hpp"
#include "imd_pair_view.hpp"
#include "scope_view.hpp"
#include "dynamics_extended_view.hpp"
#include "noise_view.hpp"
#include "reverb_view.hpp"
#include <fstream>
#include <juce_audio_formats/juce_audio_formats.h>
#include <string>
#include <algorithm>
#include <vector>
#include <functional>
#include <initializer_list>
#include <atomic>
#include <memory>
#include <thread>
#include <iostream>
#include <typeinfo>
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
using namespace juce;
namespace {
const String noValue=String::charToString(0x2014);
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
    // Use a bounded file read after the supervisor exits, not a blocking pipe drain.
    // A plugin helper process can inherit an output handle and keep a pipe open indefinitely.
    auto output=File::getSpecialLocation(File::tempDirectory).getChildFile("opa-worker-"+Uuid().toString()+".log");
    args.insert(2,"--output-file");args.insert(3,output.getFullPathName());
    ChildProcess process;
    if(!process.start(args,ChildProcess::wantStdOut|ChildProcess::wantStdErr))
        return {-1,"Could not launch worker. Keep the supplied executables together."};
    if(!process.waitForProcessToFinish(timeoutMs)) {
        process.kill();output.deleteFile();return {124,"Supervisor wait timed out."};
    }
    auto code=static_cast<int>(process.getExitCode());String result;
    {
        FileInputStream stream(output);
        if(stream.openedOk()){
            // Match the live mailbox bound. Stereo matrices exceed the old 1 MiB limit.
            constexpr int limit=32*1024*1024;
            const auto length=stream.getTotalLength();
            if(length>limit){code=code==0?1:code;result="Worker output exceeds 32 MiB limit ("+String(length)+" bytes)";}
            else{
            auto size=static_cast<int>(length);
            std::vector<char> bytes(static_cast<std::size_t>(std::max(0,size))+1);
            auto n=stream.read(bytes.data(),size);if(n>0)result=String::fromUTF8(bytes.data(),n);
            if(n!=size){code=code==0?1:code;result="Incomplete worker output read ("+String(n)+" of "+String(size)+" bytes)";}
            }
        }else {code=code==0?1:code;result="Worker output file unavailable";}
    }
    output.deleteFile();return {code,result};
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
class ValidationPanel final:public Component{
    Label summary,notice;
    TextEditor report;
    TextButton exportReport{"Export CSV"};
    String csv;
    std::unique_ptr<FileChooser> chooser;
public:
    ValidationPanel(const Result& result){
        for(auto* c:std::initializer_list<Component*>{&summary,&notice,&report,&exportReport})addAndMakeVisible(c);
        summary.setColour(Label::textColourId,ink);summary.setFont(19.f);
        notice.setColour(Label::textColourId,muted);notice.setText("Built-in mathematical references only - not commercial plugin or hardware certification.",dontSendNotification);
        report.setMultiLine(true,false);report.setReadOnly(true);report.setScrollbarsShown(true);
        report.setColour(TextEditor::backgroundColourId,panel);report.setColour(TextEditor::textColourId,ink);
        String rows;int count=0,passed=0;
        auto header=field(result.output,"validation_header");
        auto expected=field(result.output,"validation_total").getIntValue();
        for(auto& line:StringArray::fromLines(result.output)){
            if(!line.startsWith("validation_row="))continue;
            auto row=line.fromFirstOccurrenceOf("=",false,false);
            auto cells=StringArray::fromTokens(row,",","\"");
            if(cells.size()!=11)continue;
            ++count;if(cells[9]=="PASS")++passed;
            csv+=row+"\n";
            rows+=cells[9]+" | "+cells[1].unquoted()+" | "+String(cells[2].getDoubleValue(),0)+" Hz / "+cells[3]+" samples\n";
            if(cells[9]=="ERROR")rows+="  "+cells[10].unquoted()+"\n";
            else rows+="  Expected "+cells[5]+"  measured "+cells[6]+"  tolerance "+cells[8]+" "+cells[4].unquoted()+"\n";
        }
        bool complete=field(result.output,"validation_end")=="1"&&header.isNotEmpty()&&expected>0&&count==expected&&passed==field(result.output,"validation_passed").getIntValue();
        if(!complete){csv.clear();summary.setText("Validation report incomplete (worker status "+String(result.code)+")",dontSendNotification);report.setText(result.output,false);}
        else {
            csv=header+"\n"+csv;
            summary.setText(String(passed)+" / "+String(count)+" checks passed"+(passed==count&&result.code==0?" - PASS":" - REVIEW REQUIRED"),dontSendNotification);
            report.setText(rows,false);
        }
        exportReport.setEnabled(csv.isNotEmpty());
        exportReport.onClick=[this]{
            chooser=std::make_unique<FileChooser>("Export validation report",File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("OPA-validation-" OPA_APP_VERSION ".csv"),"*.csv");
            chooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
                [safe=Component::SafePointer<ValidationPanel>(this)](const FileChooser& fc){
                    if(auto* self=safe.getComponent()){
                        auto f=fc.getResult();if(f==File{})return;
                        if(!f.hasFileExtension("csv"))f=f.withFileExtension("csv");
                        self->notice.setText(f.replaceWithText(String::charToString(0xfeff)+self->csv,false,false,"\r\n")?"Validation report saved":"Validation export failed",dontSendNotification);
                    }
                });
        };
    }
    void paint(Graphics& g)override{g.fillAll(bg);}
    void resized()override{
        auto r=getLocalBounds().reduced(12);summary.setBounds(r.removeFromTop(32));notice.setBounds(r.removeFromTop(28));
        auto bottom=r.removeFromBottom(36);exportReport.setBounds(bottom.removeFromRight(140).reduced(2));
        report.setBounds(r.reduced(0,4));
    }
};
class ValidationWindow final:public DocumentWindow{
public:
    explicit ValidationWindow(const Result& result):DocumentWindow("Validation Lab",bg,DocumentWindow::closeButton){
        setUsingNativeTitleBar(true);setContentOwned(new ValidationPanel(result),true);
        setResizable(true,false);setResizeLimits(560,360,1600,1200);centreWithSize(850,540);setVisible(true);
    }
    void closeButtonPressed()override{setVisible(false);}
};
String formatHz(double hz){
    if(!std::isfinite(hz)||hz<=0)return noValue;
    const bool kilo=hz>=1000;
    auto value=String(kilo?hz/1000.:hz,kilo?2:1);
    value=value.trimCharactersAtEnd("0").trimCharactersAtEnd(".");
    return value+(kilo?" kHz":" Hz");
}
struct PlotPoint {double hz,db,phase,unwrapped;};
class ResponsePlot final:public Component {
    struct Trace{String name;std::vector<PlotPoint> points;};
    std::vector<PlotPoint> data;
    std::vector<Trace> overlays;
    std::vector<Trace> comparison;
    bool stereoScale=false;
    String frequencyMetric;
    double frequencyFloor=-200;
    std::vector<Colour> comparisonColours;
    float foregroundOpacity=1.f;
    bool pairedView=false;
    static Colour traceColour(std::size_t i){const Colour colours[]={Colour(0xffe9ad65),Colour(0xff99aaff),Colour(0xffe08cb3),Colour(0xffb7ce78),Colour(0xff73b6e5)};return colours[i%5];}
    int mode=0;
    double cursorHz=0;
    double low=std::log10(20.),high=std::log10(20000.),domainLow=std::log10(20.),domainHigh=std::log10(20000.);
    double dragLow=0,dragHigh=0;
    void range(double a,double b){double full=domainHigh-domainLow;double width=std::clamp(b-a,std::min(.15,full),full);low=std::clamp(a,domainLow,std::max(domainLow,domainHigh-width));high=low+width;repaint();}
    juce::Rectangle<float> plotBounds()const{return getLocalBounds().toFloat().reduced(8).withTrimmedLeft(53).withTrimmedBottom(25).withTrimmedTop(18);}
    double minHz()const{return std::pow(10.,low);}
    double maxHz()const{return std::pow(10.,high);}
    double value(const PlotPoint& p)const{return mode==0?p.db:mode==1?p.phase:p.unwrapped;}
public:
    void setData(std::vector<PlotPoint> p){pairedView=false;comparison.clear();comparisonColours.clear();data=std::move(p);cursorHz=0;repaint();}
    void setFrequencyMetric(String metric,double floor){frequencyMetric=metric;frequencyFloor=floor;if(metric.isEmpty())setDomain(20,20000);repaint();}
    void setDomain(double a,double b){if(a<=0||b<=a)return;auto x=std::log10(a),y=std::log10(b);if(x==domainLow&&y==domainHigh)return;domainLow=x;domainHigh=y;range(x,y);}
    void setStereoScale(bool on){stereoScale=on;repaint();}
    void setComparison(String first,std::vector<PlotPoint> a,bool showA,String second,std::vector<PlotPoint> b,bool showB){
        pairedView=true;comparison.clear();comparisonColours.clear();data.clear();cursorHz=0;
        if(showA){data=a;comparison.push_back({first,std::move(a)});comparisonColours.push_back(accent);}
        if(showB){if(data.empty())data=b;comparison.push_back({second,std::move(b)});comparisonColours.push_back(traceColour(0));}
        repaint();
    }
    std::size_t comparisonCount()const{return comparison.size();}
    void setForegroundOpacity(float v){foregroundOpacity=std::clamp(v,0.f,1.f);repaint();}
    float comparisonAlpha(std::size_t i)const{return comparison.size()>1&&i==comparison.size()-1?foregroundOpacity:1.f;}
    void clear(){pairedView=false;data.clear();comparison.clear();comparisonColours.clear();cursorHz=0;repaint();}
    bool hasData()const{return !data.empty();}
    double magnitudeSpan()const{if(data.empty())return 0;auto limits=std::minmax_element(data.begin(),data.end(),[](auto& a,auto& b){return a.db<b.db;});return limits.second->db-limits.first->db;}
    double heldMagnitudeSpan()const{if(overlays.empty()||overlays.front().points.empty())return 0;auto& points=overlays.front().points;auto limits=std::minmax_element(points.begin(),points.end(),[](auto& a,auto& b){return a.db<b.db;});return limits.second->db-limits.first->db;}
    void setMode(int m){mode=m;repaint();}
    void setZoom(bool z){if(z&&std::max(domainLow,2.)<std::min(domainHigh,4.))range(std::max(domainLow,2.),std::min(domainHigh,4.));else range(domainLow,domainHigh);}
    void hold(String name){if(data.empty())return;if(overlays.size()==5)overlays.erase(overlays.begin());overlays.push_back({std::move(name),data});repaint();}
    void clearHold(){overlays.clear();repaint();}
    void mouseWheelMove(const MouseEvent& e,const MouseWheelDetails& wheel)override{
        auto r=plotBounds();if(!r.contains(e.position)||r.getWidth()<1)return;
        auto f=std::clamp(static_cast<double>((e.position.x-r.getX())/r.getWidth()),0.,1.);
        auto center=low+f*(high-low),width=std::clamp((high-low)*std::exp(-wheel.deltaY),std::min(.15,domainHigh-domainLow),domainHigh-domainLow);
        range(center-f*width,center+(1-f)*width);mouseMove(e);
    }
    void mouseDown(const MouseEvent&)override{dragLow=low;dragHigh=high;}
    void mouseDrag(const MouseEvent& e)override{
        auto width=plotBounds().getWidth();if(width<=0)return;
        auto delta=-e.getDistanceFromDragStartX()*(dragHigh-dragLow)/width;
        range(dragLow+delta,dragHigh+delta);mouseMove(e);
    }
    void mouseDoubleClick(const MouseEvent&)override{setZoom(false);}
    void mouseMove(const MouseEvent& e)override{
        auto r=plotBounds();if(!r.contains(e.position)){cursorHz=0;repaint();return;}
        cursorHz=minHz()*std::pow(maxHz()/minHz(),(e.position.x-r.getX())/r.getWidth());repaint();
    }
    void mouseExit(const MouseEvent&)override{cursorHz=0;repaint();}
    void paint(Graphics& g)override{
        g.fillAll(panel);auto r=plotBounds();if(r.getWidth()<20||r.getHeight()<20)return;
        double lo=mode==0?(frequencyMetric.isNotEmpty()?frequencyFloor:stereoScale?-6:-24):-180,hi=mode==0?(frequencyMetric.isNotEmpty()?12:stereoScale?6:24):180;
        if(mode!=1){
            auto bounds=[&](const std::vector<PlotPoint>& series){for(auto& p:series)if(p.hz>=minHz()&&p.hz<=maxHz()){if(frequencyMetric.isEmpty())lo=std::min(lo,value(p));hi=std::max(hi,value(p));}};
            bounds(data);for(auto& trace:overlays)bounds(trace.points);for(auto& trace:comparison)bounds(trace.points);
            double step=mode==0?(frequencyMetric.isNotEmpty()?20:6):180;lo=std::floor(lo/step)*step;hi=std::ceil(hi/step)*step;
        }
        auto x=[&](double f){return r.getX()+r.getWidth()*static_cast<float>(std::log(f/minHz())/std::log(maxHz()/minHz()));};
        auto y=[&](double v){return r.getBottom()-r.getHeight()*static_cast<float>((std::clamp(v,lo,hi)-lo)/(hi-lo));};
        g.setFont(11.0f);g.setColour(muted);
        g.drawText(frequencyMetric.isNotEmpty()?frequencyMetric:mode==0?"MAGNITUDE (dB)":mode==1?"WRAPPED PHASE (degrees)":"UNWRAPPED PHASE (degrees)",r.withY(0).withHeight(18).toNearestInt(),Justification::centredLeft);
        for(int i=0;i<=4;++i){
            double v=lo+(hi-lo)*i/4;auto py=y(v);
            g.setColour(Colour(0xff37404a));g.drawHorizontalLine(static_cast<int>(py),r.getX(),r.getRight());
            g.setColour(muted);g.drawText(String(v,0),0,static_cast<int>(py)-7,55,14,Justification::centredRight);
        }
        for(double f:{1.,2.,5.,10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.,50000.,100000.}){
            if(f<minHz()||f>maxHz())continue;auto px=x(f);
            g.setColour(Colour(0xff37404a));g.drawVerticalLine(static_cast<int>(px),r.getY(),r.getBottom());
            g.setColour(muted);g.drawText(f>=1000?String(f/1000,0)+"k":String(f,0),static_cast<int>(px)-21,static_cast<int>(r.getBottom())+2,42,17,Justification::centred);
        }
        {
            Graphics::ScopedSaveState clip(g);g.reduceClipRegion(r.toNearestInt());
            auto draw=[&](const std::vector<PlotPoint>& series,Colour colour){
                Path line;bool started=false;double previous=0;
                for(auto& p:series){if(p.hz<minHz()||p.hz>maxHz())continue;double v=value(p);if(!std::isfinite(v)){started=false;continue;}
                    if(!started||(mode==1&&std::abs(v-previous)>180)){line.startNewSubPath(x(p.hz),y(v));started=true;}
                    else line.lineTo(x(p.hz),y(v));previous=v;
                }g.setColour(colour);g.strokePath(line,PathStrokeType(1.8f));
            };
            for(std::size_t i=0;i<overlays.size();++i)draw(overlays[i].points,traceColour(i));
            if(comparison.empty())draw(data,accent);else for(std::size_t i=0;i<comparison.size();++i)draw(comparison[i].points,comparisonColours[i].withAlpha(comparisonAlpha(i)));
            if(cursorHz>0){g.setColour(muted);g.drawVerticalLine(static_cast<int>(x(cursorHz)),r.getY(),r.getBottom());}
        }
        if(!comparison.empty()){
            int yLabel=20;for(std::size_t i=0;i<comparison.size();++i){g.setColour(comparisonColours[i]);g.drawFittedText(comparison[i].name,r.toNearestInt().withY(yLabel).withHeight(14).removeFromRight(210),Justification::centredRight,1);yLabel+=15;}
        }
        if(!overlays.empty()){
            int yLabel=20;for(std::size_t i=0;i<overlays.size();++i){g.setColour(traceColour(i));g.drawFittedText(overlays[i].name,r.toNearestInt().withY(yLabel).withHeight(14).removeFromRight(210),Justification::centredRight,1);yLabel+=14;}
        }
        if(data.empty()){g.setColour(muted);g.drawText(pairedView?"No visible trace data - tick a trace to display it":"Run a response measurement to display data",r.toNearestInt(),Justification::centred);}
        else if(cursorHz>0){
            auto it=std::min_element(data.begin(),data.end(),[&](auto& a,auto& b){return std::abs(a.hz-cursorHz)<std::abs(b.hz-cursorHz);});
            g.setColour(ink);g.drawText(String(it->hz,1)+" Hz  |  "+(std::isfinite(value(*it))?String(value(*it),2)+(mode==0?" dB":" deg"):String("N/A")),r.withY(0).withHeight(18).toNearestInt(),Justification::centredRight);
        }
    }
};
struct TonePlotPoint { double x,y,z=0,w=0; };
class TonePlot final:public Component {
    std::vector<TonePlotPoint> spectrum,harmonics,wave,sweep,curve,envelope,aliases,performance,imdProducts,imdLevels,imdFrequencies;
    struct MapCell {int column,row,reason;double low,high,second,third,total;int n2,n3,n;};
    struct MapColumn {double low,high;};
    std::vector<MapColumn> mapColumns;
    std::vector<MapCell> mapCells;
    int mapLevelStep=5,mapMaxLevel=0;bool imdLowAxis=false;
    std::vector<TonePlotPoint> kernels[7];
    int mode=0;
public:
    void clear(){spectrum.clear();harmonics.clear();wave.clear();sweep.clear();curve.clear();envelope.clear();aliases.clear();performance.clear();imdProducts.clear();imdLevels.clear();imdFrequencies.clear();mapColumns.clear();mapCells.clear();mapLevelStep=5;mapMaxLevel=0;imdLowAxis=false;for(auto& k:kernels)k.clear();repaint();}
    void setMode(int m){mode=m;repaint();}
    int sweepCount()const{return static_cast<int>(sweep.size());}
    int aliasCount()const{return static_cast<int>(aliases.size());}
    bool hasData()const{return !spectrum.empty()||!sweep.empty()||!curve.empty()||!performance.empty()||!kernels[0].empty()||!mapCells.empty();}
    void load(const String& output){
        clear();
        mapLevelStep=field(output,"imd_level_step").getIntValue();if(mapLevelStep<1||mapLevelStep>60||60%mapLevelStep)mapLevelStep=5;mapMaxLevel=std::clamp(field(output,"imd_max_level_dbfs").getIntValue(),-60,0);
        imdLowAxis=field(output,"imd_sweep_low_axis")=="1";
        for(auto& line:StringArray::fromLines(output)){
            auto key=line.upToFirstOccurrenceOf("=",false,false);
            auto parts=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
            auto v=[&](int i){return parts[i].getDoubleValue();};
            if(key=="spectrum"&&parts.size()==2&&v(0)>0)spectrum.push_back({v(0),v(1)});
            else if(key=="harmonic"&&parts.size()==4)harmonics.push_back({v(0),v(3),v(1),v(2)});
            else if(key=="wave"&&parts.size()==3)wave.push_back({v(0),v(1),v(2)});
            else if(key=="sweep"&&parts.size()==4)sweep.push_back({v(0),v(1),v(2),v(3)});
            else if(key=="curve"&&parts.size()==3)curve.push_back({v(0),v(1),v(2)});
            else if(key=="envelope"&&parts.size()==4)envelope.push_back({v(0),v(1),v(2),v(3)});
            else if(key=="alias"&&parts.size()==4)aliases.push_back({v(0),v(3),v(1),v(2)});
            else if(key=="imd_product"&&parts.size()==6)imdProducts.push_back({v(3),v(5),v(2),v(4)});
            else if(key=="imd_level"&&parts.size()==5)imdLevels.push_back({v(0),v(1),v(2),v(3)});
            else if(key=="imd_frequency"&&parts.size()==6)imdFrequencies.push_back({imdLowAxis?v(1):v(0),v(2),v(3),v(4)});
            else if(key=="imd_map_column"&&parts.size()==3&&v(0)==mapColumns.size()&&mapColumns.size()<121)mapColumns.push_back({v(1),v(2)});
            else if(key=="imd_map"&&parts.size()==13&&v(0)>=0&&v(0)<121&&v(1)>=-60&&v(1)<=0)
                mapCells.push_back({static_cast<int>(v(0)),static_cast<int>((v(1)+60)/mapLevelStep),0,v(2),v(3),v(4),v(5),v(6),static_cast<int>(v(7)),static_cast<int>(v(8)),static_cast<int>(v(9))});
            else if(key=="imd_map_skipped"&&parts.size()==3&&v(0)>=0&&v(0)<121&&v(1)>=-60&&v(1)<=0)
                mapCells.push_back({static_cast<int>(v(0)),static_cast<int>((v(1)+60)/mapLevelStep),static_cast<int>(v(2)),0,0,0,0,0,0,0,0});
            else if(key=="perf_block"&&parts.size()==2)performance.push_back({v(0),v(1)});
            else if(key=="kernel"&&parts.size()==4&&v(0)>=1&&v(0)<=7&&v(1)>0)kernels[static_cast<int>(v(0))-1].push_back({v(1),v(2),v(3)});
        }
        repaint();
    }
    void paintImdMap(Graphics& g,juce::Rectangle<float> r){
        const int metric=mode-15;
        g.setColour(muted);g.setFont(12.f);
        g.drawText(metric==0?"IMD MAP - TOTAL ORDERS 2-5":metric==1?"IMD MAP - SECOND ORDER":"IMD MAP - THIRD ORDER",10,0,getWidth()-20,20,Justification::centredLeft);
        if(mapColumns.empty()){g.drawText("Run Frequency x level map to display results",r.toNearestInt(),Justification::centred);return;}
        if(r.getWidth()<140||r.getHeight()<70)return;
        auto legend=r.removeFromRight(82);r.removeFromRight(8);r.removeFromBottom(14);
        int rowCount=(mapMaxLevel+60)/mapLevelStep+1;
        auto cw=r.getWidth()/static_cast<float>(mapColumns.size()),ch=r.getHeight()/static_cast<float>(rowCount);
        auto rect=[&](int col,int row){return juce::Rectangle<float>(r.getX()+col*cw,r.getBottom()-(row+1)*ch,cw,ch).reduced(.7f);};
        auto colour=[](double db){
            auto v=static_cast<float>(std::clamp((db+200.)/200.,0.,1.));
            const Colour a(0xff263763),b(0xff279e9a),c(0xfff6c85f),e(0xffd94f4f);
            if(v<.4f)return a.interpolatedWith(b,v/.4f);
            if(v<.75f)return b.interpolatedWith(c,(v-.4f)/.35f);
            return c.interpolatedWith(e,(v-.75f)/.25f);
        };
        for(int col=0;col<static_cast<int>(mapColumns.size());++col)for(int row=0;row<rowCount;++row){g.setColour(Colour(0xff303640));g.fillRect(rect(col,row));}
        for(auto& cell:mapCells){
            if(cell.column>=static_cast<int>(mapColumns.size())||cell.row<0||cell.row>=rowCount)continue;
            int n=metric==0?cell.n:metric==1?cell.n2:cell.n3;
            if(cell.reason||!n){auto box=rect(cell.column,cell.row);g.setColour(Colour(0xff555b65));g.fillRect(box);g.setColour(Colour(0xffa0a6ae));g.drawLine(box.getX(),box.getY(),box.getRight(),box.getBottom(),1.f);continue;}
            auto value=metric==0?cell.total:metric==1?cell.second:cell.third;
            g.setColour(colour(20*std::log10(std::max(1e-15,value))));g.fillRect(rect(cell.column,cell.row));
        }
        g.setColour(muted);g.setFont(10.f);
        for(int row=0;row<rowCount;row+=std::max(1,rowCount/6))g.drawText(String(row*mapLevelStep-60),0,static_cast<int>(r.getBottom()-(row+.5f)*ch)-7,48,14,Justification::centredRight);
        for(int col=0;col<static_cast<int>(mapColumns.size());++col){
            if(col!=0&&col!=static_cast<int>(mapColumns.size())-1&&col%std::max(1,static_cast<int>(mapColumns.size()/5)))continue;
            if(col>0&&col<static_cast<int>(mapColumns.size())-1&&(mapColumns.size()-1-col)*cw<48)continue;
            auto x=r.getX()+(col+.5f)*cw;
            g.drawText(formatHz(imdLowAxis?mapColumns[col].low:mapColumns[col].high),static_cast<int>(x)-31,static_cast<int>(r.getBottom())+2,62,14,Justification::centred);
        }
        g.drawText(imdLowAxis?"Requested low tone (Hz) | input peak dBFS":"Requested high tone (Hz) | input peak dBFS",r.toNearestInt().withY(static_cast<int>(r.getBottom())+16).withHeight(14),Justification::centred);
        auto bar=legend.removeFromLeft(18);for(int i=0;i<100;++i){g.setColour(colour(-2.*i));g.fillRect(bar.getX(),bar.getY()+i*bar.getHeight()/100.f,bar.getWidth(),bar.getHeight()/100.f+1);}
        g.setColour(muted);for(int i=0;i<=4;++i)g.drawText(String(-50*i)+" dB",legend.toNearestInt().withY(static_cast<int>(bar.getY()+i*bar.getHeight()/4)-7).withHeight(14),Justification::centredLeft);
        g.drawText("Gray: pending",static_cast<int>(bar.getX())-2,static_cast<int>(r.getBottom())+2,96,14,Justification::centredLeft);
        g.drawText("Slash: N/A",static_cast<int>(bar.getX())-2,static_cast<int>(r.getBottom())+16,96,14,Justification::centredLeft);
    }
    void paintImd(Graphics& g,juce::Rectangle<float> r){
        bool product=mode==12, freq=mode==14;
        auto& points=product?imdProducts:freq?imdFrequencies:imdLevels;
        g.setColour(muted);g.setFont(12.f);
        g.drawText(product?"IMD PRODUCTS (dB relative to combined output carriers)":freq?(imdLowAxis?"IMD vs LOW TONE FREQUENCY (dB ratio)":"IMD vs HIGH TONE FREQUENCY (dB ratio)"):"IMD vs COMBINED INPUT PEAK (dB ratio)",10,0,getWidth()-20,20,Justification::centredLeft);
        if(points.empty()){g.drawText("Run the matching IMD test to display results",r.toNearestInt(),Justification::centred);return;}
        double xl=product?std::max(1.,points.front().x):freq?points.front().x:-60.,xh=product||freq?points.back().x:0.;
        if(xh<=xl)xh=product||freq?xl*2:xl+1;
        auto db=[](double v){return 20*std::log10(std::max(1e-15,v));};
        double yl=-200,yh=12;
        for(auto& q:points)yh=std::max(yh,product?q.y:std::max({db(q.y),db(q.z),db(q.w)}));
        auto x=[&](double f){return r.getX()+r.getWidth()*static_cast<float>(product||freq?std::log(f/xl)/std::log(xh/xl):(f-xl)/(xh-xl));};
        auto y=[&](double v){return r.getBottom()-r.getHeight()*static_cast<float>((std::clamp(v,yl,yh)-yl)/(yh-yl));};
        g.setFont(10.f);for(int i=0;i<=6;++i){double value=yl+(yh-yl)*i/6;auto yy=y(value);g.setColour(Colour(0xff37404a));g.drawHorizontalLine(static_cast<int>(yy),r.getX(),r.getRight());g.setColour(muted);g.drawText(String(value,0),0,static_cast<int>(yy)-7,54,14,Justification::centredRight);}
        for(int i=0;i<=6;++i){double f=product||freq?xl*std::pow(xh/xl,i/6.):xl+(xh-xl)*i/6.;auto xx=x(f);g.setColour(Colour(0xff37404a));g.drawVerticalLine(static_cast<int>(xx),r.getY(),r.getBottom());g.setColour(muted);g.drawText(product||freq?formatHz(f):String(f,0),static_cast<int>(xx)-32,static_cast<int>(r.getBottom())+2,64,14,Justification::centred);}
        const Colour colours[]={Colour(0xffe9ad65),Colour(0xff99aaff),accent};
        if(product){for(auto& q:points){g.setColour(q.z==2?colours[0]:q.z==3?colours[1]:accent);if(q.y<=yl)g.fillEllipse(x(q.x)-2,r.getBottom()-3,4,4);else g.drawLine(x(q.x),r.getBottom(),x(q.x),y(q.y),2.f);}}
        else for(int j=0;j<3;++j){g.setColour(colours[j]);for(auto& q:points){auto yy=std::clamp(y(db(j==0?q.y:j==1?q.z:q.w)),r.getY()+3.f,r.getBottom()-3.f);g.fillEllipse(x(q.x)-2.5f,yy-2.5f,5.f,5.f);}}
        for(int j=0;j<3;++j){g.setColour(colours[j]);g.drawText(j==0?"Order 2":j==1?"Order 3":product?"Orders 4-5":"Total 2-5",static_cast<int>(r.getRight())-90,static_cast<int>(r.getY())+j*15,85,14,Justification::centredRight);}
    }
    void paintAdvanced(Graphics& g,juce::Rectangle<float> r){
        const bool hammer=mode==9;
        g.setColour(muted);g.setFont(12.f);g.drawText(hammer?"HAMMERSTEIN MODEL - SCALED BRANCH MAGNITUDE (dB)":"OFFLINE PROCESSING TIME PER BLOCK (microseconds)",10,0,getWidth()-20,20,Justification::centredLeft);
        if(hammer?kernels[0].empty():performance.empty()){g.drawText("Click Measure to run this analysis",r.toNearestInt(),Justification::centred);return;}
        double lo=hammer?-140:0,hi=hammer?12:1;
        if(hammer){for(auto& k:kernels)for(auto& p:k)hi=std::max(hi,p.y);}
        else for(auto& p:performance)hi=std::max(hi,p.y*1.05);
        double xmin=hammer?kernels[0].front().x:1,xmax=hammer?kernels[0].back().x:performance.back().x;
        if(xmax<=xmin)xmax=xmin+1;
        auto x=[&](double v){return r.getX()+r.getWidth()*static_cast<float>(hammer?std::log(v/xmin)/std::log(xmax/xmin):(v-xmin)/(xmax-xmin));};
        auto y=[&](double v){return r.getBottom()-r.getHeight()*static_cast<float>((std::clamp(v,lo,hi)-lo)/(hi-lo));};
        g.setFont(10.f);
        for(int i=0;i<=4;++i){auto value=lo+(hi-lo)*i/4;auto yy=y(value);g.setColour(Colour(0xff37404a));g.drawHorizontalLine(static_cast<int>(yy),r.getX(),r.getRight());g.setColour(muted);g.drawText(String(value,0),0,static_cast<int>(yy)-7,54,14,Justification::centredRight);}
        auto tick=[&](double f){auto xx=x(f);g.setColour(Colour(0xff37404a));g.drawVerticalLine(static_cast<int>(xx),r.getY(),r.getBottom());g.setColour(muted);g.drawText(hammer?formatHz(f):String(f,0),static_cast<int>(xx)-27,static_cast<int>(r.getBottom())+2,54,14,Justification::centred);};
        if(hammer){for(double f:{20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.})if(f>=xmin&&f<=xmax)tick(f);}
        else for(int i=0;i<=4;++i)tick(xmin+(xmax-xmin)*i/4);
        const Colour colours[]={accent,Colour(0xffe9ad65),Colour(0xff99aaff),Colour(0xffe08cb3),Colour(0xffb7ce78),Colour(0xff73b6e5),Colour(0xfff4e68b)};
        auto draw=[&](const std::vector<TonePlotPoint>& points,Colour c){Path path;bool first=true;for(auto& p:points){if(first){path.startNewSubPath(x(p.x),y(p.y));first=false;}else path.lineTo(x(p.x),y(p.y));}g.setColour(c);g.strokePath(path,PathStrokeType(1.4f));};
        if(hammer){for(int k=0;k<7;++k){draw(kernels[k],colours[k]);g.setColour(colours[k]);g.drawText("Order "+String(k+1),static_cast<int>(r.getRight())-58,static_cast<int>(r.getY())+k*14,56,14,Justification::centredRight);}}
        else draw(performance,accent);
        g.setColour(muted);g.drawText(hammer?"Output frequency | model fit, not direct harmonic levels":"Block index | elapsed time, not system CPU utilization",r.withY(r.getBottom()+14).withHeight(12).toNearestInt(),Justification::centred);
    }
    void paint(Graphics& g)override{
        g.fillAll(panel);
        auto r=getLocalBounds().toFloat().reduced(8).withTrimmedLeft(48).withTrimmedTop(22).withTrimmedBottom(26);
        if(r.getWidth()<20||r.getHeight()<20)return;
        if(mode>=15){paintImdMap(g,r);return;}
        if(mode>=12){paintImd(g,r);return;}
        if(mode==9||mode==10){paintAdvanced(g,r);return;}
        bool isSpec=mode==0||mode==11,isHarm=mode==1||mode==8,isWave=mode==2,isTransfer=mode==3,isSweep=mode==4,isCurve=mode==5,isEnvelope=mode==6,isGain=mode==7;
        auto& points=mode==8?aliases:isSpec?spectrum:isHarm?harmonics:isSweep?sweep:isCurve?curve:(isEnvelope||isGain)?envelope:wave;
        String heading=mode==11?"NULL RESIDUAL SPECTRUM (first window, dBFS peak/bin)":mode==8?"FOLDED HARMONIC CANDIDATES (dBc)":isSpec?"OUTPUT SPECTRUM (dBFS peak/bin)":isHarm?"HARMONICS (dBc)":isWave?"INPUT / OUTPUT WAVEFORM":isTransfer?"INPUT / OUTPUT TRANSFER (XY)":isCurve?"STATIC INPUT / OUTPUT (dBFS)":isEnvelope?"STEPPED TONE LEVEL (dBFS)":isGain?"GAIN CHANGE OVER TIME (dB)":"DISTORTION VS INPUT LEVEL";
        g.setColour(muted);g.setFont(12.0f);g.drawText(heading,10,0,getWidth()-20,20,Justification::centredLeft);
        if(points.empty()){g.drawText(mode==8?"No unambiguous folded orders, or no measurement yet":"Run a matching analysis to display measured data",r.toNearestInt(),Justification::centred);return;}
        double xl=isSpec?std::max(1.0,points.front().x):isHarm?0.5:isWave?0:isTransfer?-1:(isEnvelope||isGain)?0:-60;
        double xh=isSpec?points.back().x:isHarm?points.back().x+0.5:isWave?points.back().x:isTransfer?1:(isEnvelope||isGain)?points.back().x:0;
        double yl=isSpec?-150:isHarm?-150:isSweep?-200:(isCurve||isEnvelope)?-70:isGain?-30:-1;
        double yh=isSpec?12:isHarm?6:isSweep?12:(isCurve||isEnvelope||isGain)?12:1;
        if(isWave||isTransfer){
            double max=1;for(auto& p:wave)max=std::max({max,std::abs(p.y),std::abs(p.z)});
            yl=-max;yh=max;if(isTransfer){xl=-max;xh=max;}
        }
        if(isCurve||isEnvelope||isGain){
            for(auto& p:points){double v=isGain?p.w:isCurve?p.y:p.z;yl=std::min(yl,v);yh=std::max(yh,v);}
        }
        auto x=[&](double v){return r.getX()+r.getWidth()*static_cast<float>(isSpec?std::log(v/xl)/std::log(xh/xl):(v-xl)/(xh-xl));};
        auto y=[&](double v){return r.getBottom()-r.getHeight()*static_cast<float>((v-yl)/(yh-yl));};
        auto db=[](double a){return 20*std::log10(std::max(1e-15,a));};
        g.setFont(10.0f);
        for(int i=0;i<=4;++i){
            auto v=yl+(yh-yl)*i/4;auto py=y(v);
            g.setColour(Colour(0xff37404a));g.drawHorizontalLine(static_cast<int>(py),r.getX(),r.getRight());
            g.setColour(muted);g.drawText(String(v,isWave||isTransfer?2:0),0,static_cast<int>(py)-7,54,14,Justification::centredRight);
        }
        auto tick=[&](double f){
            auto px=x(f);g.setColour(Colour(0xff37404a));g.drawVerticalLine(static_cast<int>(px),r.getY(),r.getBottom());
            g.setColour(muted);String label=mode==8?("H"+String(f,0)):isSpec&&f>=1000?String(f/1000,0)+"k":String(f,isWave||isTransfer?2:0);
            g.drawText(label,static_cast<int>(px)-25,static_cast<int>(r.getBottom())+1,50,15,Justification::centred);
        };
        if(isSpec){for(double f:{10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.,50000.,100000.})if(f>=xl&&f<=xh)tick(f);}
        else if(isHarm){for(auto& p:points)tick(p.x);}
        else for(int i=0;i<=4;++i)tick(xl+(xh-xl)*i/4);
        {
            Graphics::ScopedSaveState clip(g);g.reduceClipRegion(r.toNearestInt());
            auto draw=[&](bool second,Colour c){
                Path path;bool start=true;
                for(auto& p:points){
                    double xv=isTransfer?p.y:p.x;
                    double v=isTransfer?p.z:isSweep?db(second?p.z:p.y):isGain?p.w:isCurve?(second?p.y:p.x):second?p.z:p.y;
                    auto px=x(xv),py=y(std::clamp(v,yl,yh));
                    if(start){path.startNewSubPath(px,py);start=false;}else path.lineTo(px,py);
                }
                g.setColour(c);g.strokePath(path,PathStrokeType(1.6f));
                if(isSweep)for(auto& p:points){auto yy=std::clamp(y(std::clamp(db(second?p.z:p.y),yl,yh)),r.getY()+2.f,r.getBottom()-2.f);g.fillEllipse(x(p.x)-2.f,yy-2.f,4.f,4.f);}
            };
            if(isHarm){for(auto& p:points){
                g.setColour(p.x==1?accent:Colour(0xffe9ad65));
                auto py=y(std::clamp(p.y,yl,yh));g.fillRect(x(p.x)-5,py,10.0f,r.getBottom()-py);
                if(mode==8&&p.y>-145){g.setFont(9.0f);g.drawText(String(p.w/1000,1)+"k",static_cast<int>(x(p.x))-23,static_cast<int>(py)-13,46,12,Justification::centred);}
            }}
            else {draw(false,accent);if(isWave||isSweep||isEnvelope||isCurve)draw(true,Colour(0xffe9ad65));}
        }
        g.setColour(muted);g.drawText(isSpec?"Hz":isHarm?"Harmonic order":isWave?"ms  |  green: input  /  orange: output":isTransfer?"Input amplitude (linear)":isCurve?"Input dBFS  |  green: unity / orange: measured output":isEnvelope?"ms  |  green: input / orange: output":isGain?"ms  |  measured gain (output minus input)":"Input dBFS  |  green: THD  /  orange: THD+N",r.withY(r.getBottom()+14).withHeight(12).toNearestInt(),Justification::centred);
    }
};
class MainView final : public Component, private ListBoxModel, private Timer {
    LookAndFeel_V4 theme;
    Label title,sub,heading,status,details,sourceLabel,uiPulse;
    unsigned uiPulseCount=0;
    TextEditor search;
    TextButton linearTab{"Linear"},harmonicTab{"Harmonic"},scopeTab{"Scope"},dynamicsTab{"Dynamics"},aliasTab{"Aliasing"},sweepTab{"Sweep"},hammerTab{"Hammerstein"},perfTab{"Performance"},nullTab{"Null Test"},imdTab{"IMD"},stereoTab{"Stereo"},noiseTab{"Noise"},reverbTab{"Reverb"},advanced{"Settings"};
    bool advancedOpen=false,filtering=false,sessionReady=false,workflowTest=false;
    String queuedPath,editorFailure;
    int queuedAddChain=-1;
    StringArray allPaths;
    double testStarted=0;
    int testPhase=0;
    String testPlugin;
    TextButton discover{"Discover"},browse{"Add plugin"},reference{"Self-test"},measure{"Measure"},inspect{"Rescan type"};
    ListBox list{"Plugins",this};
    TextButton editPlugin{"Open plugin UI"},applyParam{"Apply value"},resetSettings{"Reset settings"},closeEditor{"Close plugin UI"},genericParams{"CLAP params"};
    ToggleButton autoRefresh{"Auto refresh"},driveMeters{"Drive meters"},showMeasureEditors{"Show measurement editors"};
    ComboBox stereoPath,stereoMethod;
    ComboBox sweepKind,sweepMetric,sweepDensity,sweepBasis,sweepFloor;
    TextEditor sweepStart,sweepStop;
    ComboBox spectrogramCurve,spectrogramDuration,spectrogramFft,spectrogramOverlap,spectrogramChannel,spectrogramAxis,spectrogramTop;
    TextButton spectrogramPng{"Export PNG"},spectrogramReset{"Reset zoom"};
    opa::SpectrogramView spectrogramPlot;
    opa::DistortionMapView distortionMapPlot;
    ComboBox mapDensity,mapLow,mapHigh,mapStep;
    bool distortionMapSelected()const{return analysis.getSelectedId()==3&&sweepKind.getSelectedId()==4;}
    bool spectrogramSelected()const{return analysis.getSelectedId()==3&&sweepKind.getSelectedId()==3;}
    std::array<std::array<std::vector<PlotPoint>,22>,5> frequencyCurves;
    int measuredSweepBasis=0;
    bool frequencySweepSelected()const{return analysis.getSelectedId()==3&&sweepKind.getSelectedId()==2;}
    void appendSweep(StringArray& args)const{
        if(distortionMapSelected()){
            args.add("distortion-map");args.add(sweepStart.getText().trim());args.add(sweepStop.getText().trim());
            args.add(String(mapDensity.getSelectedId()));args.add(String(mapLow.getSelectedId()-101));args.add(String(mapHigh.getSelectedId()-101));args.add(String(mapStep.getSelectedId()));args.add(String(spectrogramChannel.getSelectedId()-1));return;
        }
        if(spectrogramSelected()){
            args.add("spectrogram");args.add(sweepStart.getText().trim());args.add(sweepStop.getText().trim());
            args.add(String(spectrogramDuration.getSelectedId()));args.add(String(spectrogramFft.getSelectedId()));args.add(String(spectrogramOverlap.getSelectedId()));
            args.add(String(spectrogramChannel.getSelectedId()-1));args.add(String(spectrogramCurve.getSelectedId()-1));return;
        }
        if(!frequencySweepSelected()){args.add("sweep");return;}
        args.add("frequency-sweep");args.add(sweepStart.getText().trim());args.add(sweepStop.getText().trim());
        args.add(String(sweepDensity.getSelectedId()));args.add(String(sweepBasis.getSelectedId()-1));
    }
    ToggleButton stereoFirst{"First"},stereoSecond{"Second"};
    Slider stereoOpacity;
    Label stereoOpacityLabel;
    static String stereoName(int id){const char* names[]={"Left (L -> L)","Right -> Left","Left -> Right","Right (R -> R)","Mid (M -> M)","Side -> Mid","Mid -> Side","Side (S -> S)"};return names[id];}
    std::array<std::vector<PlotPoint>,8> stereoPoints;
    TextButton exportCsv{"Export CSV"},savePreset{"Save preset"},loadPreset{"Load preset"},openLogs{"Logs"};
    TextButton hardwareButton{"Hardware settings"},validationButton{"Validation Lab"},deepButton{"Deep Capture"},resumeButton{"Resume"},replicaButton{"Replica test"},datasetButton{"Datasets"};
    std::unique_ptr<opa::HardwareDeepDataset> hardwareDeep;
    std::size_t hardwareDeepSignal=0,hardwareDeepAnalysis=0;
    bool hardwareDeepClosing=false;
    ToggleButton hardwareTarget{"External hardware"},hardwareArm{"Arm hardware"};
    TextButton hardwareRaw{"Export I/O WAVs"};
    String hardwareArmedRoute;
    int savedPluginRate=48000,savedPluginBlock=512,savedPluginLevel=83,savedPluginMethod=3;
    bool hardwareMode()const{return hardwareTarget.getToggleState();}
    bool hardwareTabSupported(int id)const{return id==1||id==2||id==3||id==4||id==5||id==6||id==8||id==9||id==11||id==12||(id==10&&hardwareWindow&&hardwareWindow->view().stereoEnabled());}
    void disarmHardware(){hardwareArm.setToggleState(false,dontSendNotification);hardwareArmedRoute.clear();}
    std::unique_ptr<ValidationWindow> validationWindow;
    std::unique_ptr<DeepInspectorWindow> datasetWindow;
    std::unique_ptr<opa::HardwareWindow> hardwareWindow;
    TextButton chainsButton{"Chains"},addStage{"Add selected"},bypassStage{"Bypass"},removeStage{"Remove"},compareChains{"Measure chains"},editStage{"Edit selected stage"};
    ComboBox chainChoice,stageChoice;
    TextButton moveStageUp{"Move up"},moveStageDown{"Move down"},saveChains{"Save chains"},loadChains{"Load chains"};
    std::unique_ptr<FileChooser> chainChooser;
    bool measureAfterStageSave=false;
    bool hasChains()const{return !chains[0].empty()||!chains[1].empty();}
    bool chainTarget()const{return !hardwareMode()&&chainsOpen&&hasChains();}
    Label chainSummary;
    struct ChainStage {String path,name;int index=0;File state;bool bypass=false;int revision=0;bool stateFailed=false;};
    bool stageEditing=false,liveChain=false;
    enum class ChainExit { none, hide, nullTest, savePreset };
    ChainExit chainExit=ChainExit::none;
    int liveChainIndex=0;
    TextButton liveChainButton{"Open live chain"};
    String stageEditorTitle;
    std::vector<ChainStage> chains[2];
    bool chainsOpen=false;
    ComboBox nullSignal,nullDuration,nullChannels,nullBasis;
    ComboBox imdPreset,imdRun,imdView,imdStrategy,imdResolution,imdStep,imdPairFloor,imdPairTop;
    opa::ImdPairView imdPairPlot;
    bool pairMapSelected()const{return analysis.getSelectedId()==9&&imdRun.getSelectedId()==5;}
    void updatePairDisplay(){imdPairPlot.setDisplay(imdView.getSelectedId()-5,-imdPairFloor.getSelectedId(),imdPairTop.getSelectedId()-101); }
    TextEditor imdStart,imdStop,imdSpacing;
    Label imdStartLabel,imdStopLabel,imdSpacingLabel;
    TextEditor imdLow,imdHigh,imdRatio;
    Label imdLowLabel,imdHighLabel,imdRatioLabel;
    ToggleButton nullAlign{"Align latency"},nullMatch{"Gain match"},nullRepeat{"Repeat A as B"};
    TextButton nullImport{"Import WAV"},nullExport{"Export WAVs"};
    File importedWav,nullDir;
    std::unique_ptr<FileChooser> nullChooser;
    opa::NullAudio nullInput,nullA,nullB;
    bool hardwareNullAReady=false;
    String hardwareNullRoute;
    std::size_t hardwareNullDelayL=0,hardwareNullDelayR=0;
    TextButton hardwareNullReset{"Reset A/B"};
    std::optional<opa::NullResult> nullResult;
    String nullDescription;
    bool nullRendering=false;
    File diagnosticFile;
    bool diagnosticFailed=false;
    static constexpr int64 logLimit=4*1024*1024;
    std::unique_ptr<FileChooser> presetChooser;
    std::unique_ptr<FileChooser> exportChooser;
    // Directory-only save-mode browser: enables JUCE's New Folder button,
    // but neither its label nor its primary action implies opening/saving a file.
    struct DeepFolderBrowser final:FileBrowserComponent{
        explicit DeepFolderBrowser(const File& initial)
            :FileBrowserComponent(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectDirectories,initial,nullptr,nullptr){
            setFilenameBoxLabel("Folder:");
        }
        String getActionVerb()const override{return "Use folder";}
    };
    struct DeepFolderPicker{
        std::unique_ptr<DeepFolderBrowser> browser;
        std::unique_ptr<FileChooserDialogBox> dialog;
        DeepFolderPicker(const String& title,const File& initial,Component* parent){
            browser=std::make_unique<DeepFolderBrowser>(initial);
            dialog=std::make_unique<FileChooserDialogBox>(title,
                "Choose an existing folder, type a new folder name, or click New Folder. OPA will create a separate dataset subfolder here.",
                *browser,false,panel,parent);
        }
    };
    std::unique_ptr<DeepFolderPicker> deepChooser;
    std::map<std::string,std::string> measurementMeta;
    String lastCsv;
    std::vector<opa::CsvTable> lastTables;
    File sessionDir;
    bool sessionRunning=false,sessionPending=false,sessionClosing=false;
    int sessionMode=0;
    double lastRequest=0,lastSessionResult=0,imdLastProgress=0,imdLastPaint=0,softCancelAt=0;
    int imdProgressSeen=0,imdRendered=0;
    String imdProgressData;
    File offlineImdDir;
    int offlineImdSeen=-1;
    double offlineImdFinalAt=0,offlineImdProgressAt=0;
    String offlineImdSnapshot;
    ComboBox paramChoice;
    TextEditor paramValue;
    struct Param {String id,name;double min,max,value;};
    std::vector<Param> parameters;
    std::map<String,File> savedStates;
    std::set<String> failedLibraryStates;
    std::map<String,std::map<String,String>> overrides;
    File stateDirectory=File::getSpecialLocation(File::tempDirectory).getChildFile("opa-"+Uuid().toString());
    ComboBox linearMethod,types,analysis,rate,block,fftSize,level,phaseView,toneFrequency,toneView,dynamicsView,stepHigh,stepDuration;
    ComboBox scopeShape,scopeCycles,scopeChannel;
    ComboBox noiseMode,noiseAverages,noiseChannel,noiseSettle,noiseView,noiseFloor,noiseFft;
    opa::NoiseView noisePlot;
    ComboBox reverbDuration,reverbSettle,reverbChannel,reverbView,reverbBand,reverbFloor,reverbExcitation,reverbPath;
    ToggleButton irNormalize{"Normalize"},irTrim{"Trim tail"},irLatency{"Restore latency"};
    TextButton reverbWav{"Export IR WAV"};
    TextButton reverbRaw{"Export IR CSV"},reverbZoom{"Reset zoom"};
    opa::ReverbView reverbPlot;
    bool reverbSelected()const{return analysis.getSelectedId()==12;}
    void appendReverb(StringArray& args)const{args.add("reverb");args.add(String(reverbDuration.getSelectedId()));args.add(String(reverbChannel.getSelectedId()-1));args.add(String(reverbSettle.getSelectedId()/10.,1));args.add(String(reverbExcitation.getSelectedId()==1?0:reverbExcitation.getSelectedId()==2?2:5));}
    void updateReverbDisplay(){reverbPlot.display(reverbView.getSelectedId()-1,reverbBand.getSelectedId()-1,-reverbFloor.getSelectedId());}
    bool noiseSelected()const{return analysis.getSelectedId()==11;}
    void appendNoise(StringArray& args)const{args.add("noise");args.add(String(noiseMode.getSelectedId()-1));args.add(String(noiseAverages.getSelectedId()));args.add(String(noiseChannel.getSelectedId()-1));args.add(String(noiseSettle.getSelectedId()/10.,1));}
    void updateNoiseDisplay(){noisePlot.display(noiseView.getSelectedId()-1,-noiseFloor.getSelectedId());}
    ComboBox dynamicsRun,dynamicView,dynamicLow,dynamicHigh,dynamicSettle,dynamicUp,dynamicDown,dynamicChannel;
    opa::DynamicView dynamicPlot;
    bool extendedDynamics()const{return analysis.getSelectedId()==4&&dynamicsRun.getSelectedId()>=2;}
    void appendDynamics(StringArray& args)const{
        if(!extendedDynamics()){
            args.add("dynamics");args.add("-36");args.add(String(stepHigh.getSelectedId()-101));
            auto seconds=stepDuration.getSelectedId();args.add(String(seconds));args.add(String(seconds));args.add(String(seconds*2));return;
        }
        bool ramp=dynamicsRun.getSelectedId()==2;
        args.add(ramp?"dynamics-ramp":"dynamics-step");args.add(String(dynamicLow.getSelectedId()-101));args.add(String(dynamicHigh.getSelectedId()-101));
        args.add(String(dynamicSettle.getSelectedId()/10.,1));args.add(String(dynamicUp.getSelectedId()/10.,1));args.add(String(dynamicDown.getSelectedId()/10.,1));args.add(String(dynamicChannel.getSelectedId()-1));
    }
    Slider scopeDelay;
    ToggleButton scopeInput{"Input"},scopeOutput{"Output"};
    TextButton scopeReset{"Reset shift"};
    opa::ScopeView scopePlot;
    bool extendedScope()const{return analysis.getSelectedId()==1&&toneView.getSelectedId()>=5;}
    void appendScope(StringArray& args)const{args.add("scope");args.add(String(scopeShape.getSelectedId()-1));args.add(String(scopeCycles.getSelectedId()));args.add(String(scopeChannel.getSelectedId()-1));}
    void updateScopeDisplay(){scopePlot.setDisplay(toneView.getSelectedId()==6,static_cast<int>(scopeDelay.getValue()),scopeInput.getToggleState(),scopeOutput.getToggleState());}

    TextButton hold{"Hold trace"},clearHold{"Clear hold"},zoom{"Zoom"};
    ResponsePlot plot;
    TonePlot tonePlot;
    TextEditor log;
    StringArray paths;
    std::unique_ptr<FileChooser> chooser;
    std::thread worker;
    File workerCancel;
    bool cancelRequested=false;
    String cancelReason;
    double closeRequestedAt=0,workerStartedAt=0;
    int deepWorkerDeadlineMinutes=0,deepElapsedSeconds=-1;
    File deepProgressFolder;
    int deepExpectedPoints=0,deepExpectedUnits=0,deepLastPointElapsed=0,deepRawPerPoint=0,deepTestsPerPoint=0,deepReusedPoints=0,deepResumeElapsed=0;
    bool deepAwaitingRestore=false;
    std::unique_ptr<FileChooser> resumeChooser;
    opa::DeepProgress deepProgressState;
    double deepProgressFraction=0;
    ProgressBar deepProgressBar{deepProgressFraction};
    Label deepProgressLabel;
    void showDeepProgress(bool show){
        deepProgressBar.setVisible(show);deepProgressLabel.setVisible(show);resized();
    }
    TextButton cancelWork{"Cancel"};
    bool busy=false;
    String currentPath;
    String gain=noValue,thd=noValue,thdn=noValue,latency=noValue,frequency=noValue;
    bool valid=false;
    void initDiagnostics(){
        auto dir=File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("OpenPluginAnalyzer").getChildFile("logs");
        if(dir.createDirectory().failed()){diagnosticFailed=true;return;}
        diagnosticFile=dir.getChildFile("session-"+Time::getCurrentTime().formatted("%Y%m%d-%H%M%S")+"-"+Uuid().toString().substring(0,8)+".log");
        diagnostic("START","OpenPluginAnalyzer " OPA_APP_VERSION " | "+SystemStats::getOperatingSystemName()+" | CPU: "+SystemStats::getCpuModel());
        // Retain at most 20 previous logs; never delete the current session.
        auto files=dir.findChildFiles(File::findFiles,false,"session-*.log");
        std::sort(files.begin(),files.end(),[](const File& a,const File& b){return a.getLastModificationTime()>b.getLastModificationTime();});
        for(int i=20;i<files.size();++i)if(files[i]!=diagnosticFile)files[i].deleteFile();
    }
    void diagnostic(const String& event,const String& body){
        if(diagnosticFailed||diagnosticFile==File{})return;
        if(diagnosticFile.existsAsFile()&&diagnosticFile.getSize()>=logLimit){
            auto previous=diagnosticFile.withFileExtension("previous.log");
            if(!diagnosticFile.moveFileTo(previous)){diagnosticFailed=true;return;}
        }
        auto bounded=body.substring(0,65536);
        if(body.length()>bounded.length())bounded+="\n[output truncated]";
        if(!diagnosticFile.appendText(Time::getCurrentTime().toISO8601(true)+" ["+event+"] "+bounded+"\n",false,false,"\n"))diagnosticFailed=true;
    }
    void diagnosticResult(const String& label,const Result& r){
        String output;
        if(r.code!=0)output=r.output;
        else{
            for(auto& line:StringArray::fromLines(r.output)){
                if(line.startsWith("reverb_raw")||line.startsWith("reverb_decay=")||line.startsWith("noise_psd=")||line.startsWith("dynamic_sample=")||line.startsWith("scope_sample=")||line.startsWith("imd_pair_cell=")||line.startsWith("imd_pair_axis=")||line.startsWith("imd_pair_skipped=")||line.startsWith("distortion_map_cell=")||line.startsWith("distortion_map_harmonic=")||line.startsWith("distortion_map_frequency=")||line.startsWith("spectrogram_row=")||line.startsWith("frequency_sweep=")||line.startsWith("frequency_harmonic=")||line.startsWith("stereo_point=")||line.startsWith("point=")||line.startsWith("wave=")||line.startsWith("spectrum=")||
                   line.startsWith("envelope=")||line.startsWith("harmonic=")||line.startsWith("curve=")||
                   line.startsWith("imd_map=")||line.startsWith("imd_map_column=")||line.startsWith("imd_product=")||line.startsWith("imd_level=")||line.startsWith("imd_frequency=")||line.startsWith("alias=")||line.startsWith("sweep=")||line.startsWith("kernel=")||line.startsWith("perf_block="))continue;
                output+=line+"\n";
            }
        }
        diagnostic("RESULT",label+" | exit="+String(r.code)+"\n"+output);
    }
    int selectedChain()const{return chainChoice.getSelectedId()==2?1:0;}
    void invalidateChainResult(){
        clearResult();plot.clearHold();
        status.setText("Chain changed - measure again",dontSendNotification);
    }
    String stageLabel(const ChainStage& stage)const{
        return stage.name+(stage.bypass?" [bypass]":"")+(stage.stateFailed?" [SAVE FAILED]":stage.state==File{}?" [defaults]":" [state "+String(stage.revision)+"]");
    }
    bool chainUsable(int index)const{
        for(auto& stage:chains[index])if(!stage.bypass&&(stage.stateFailed||(stage.state!=File{}&&!stage.state.existsAsFile())))return false;
        return true;
    }
    String stageStatePath(const ChainStage& stage)const{
        return stage.state==File{}?"-":stage.state.getFullPathName();
    }
    bool libraryEditorReady()const{return sessionRunning&&sessionReady&&!sessionClosing&&!stageEditing&&!liveChain;}
    bool chainEditorReady()const{return liveChain&&sessionReady&&!sessionPending&&!sessionClosing;}
    void refreshChain(){
        auto& stages=chains[selectedChain()];auto previous=stageChoice.getSelectedId();
        stageChoice.clear(dontSendNotification);
        for(std::size_t i=0;i<stages.size();++i)stageChoice.addItem(String(i+1)+". "+stageLabel(stages[i]),static_cast<int>(i+1));
        if(!stages.empty())stageChoice.setSelectedId(std::clamp(previous,1,static_cast<int>(stages.size())),dontSendNotification);
        chainSummary.setText(liveChain?"LIVE - stop & save to edit order":"A: "+String(chains[0].size())+" stages  |  B: "+String(chains[1].size())+" stages",dontSendNotification);
        auto i=stageChoice.getSelectedId();bypassStage.setButtonText(i>0&&i<=static_cast<int>(stages.size())&&stages[i-1].bypass?"Enable":"Bypass");
        addStage.setEnabled((!busy||(libraryEditorReady()&&!sessionPending))&&queuedAddChain<0&&types.getSelectedId()>0&&stages.size()<6);
        addStage.setButtonText(libraryEditorReady()?"Save and add":"Add selected");
        bypassStage.setEnabled(!busy&&i>0);removeStage.setEnabled(!busy&&i>0);moveStageUp.setEnabled(!busy&&i>1);moveStageDown.setEnabled(!busy&&i>0&&i<static_cast<int>(stages.size()));saveChains.setEnabled((!busy&&hasChains())||chainEditorReady());loadChains.setEnabled(!busy);
        editStage.setEnabled(chainEditorReady()||(!busy&&i>0)||(stageEditing&&sessionReady&&!sessionClosing));
        editStage.setButtonText(liveChain?"Stop & save":stageEditing?"Show stage UI":"Edit selected stage");
        liveChainButton.setTooltip("Open persistent VST3 chain editors; active CLAP stages use separate stage editing");liveChainButton.setButtonText(liveChain?"Show chain editors":"Open live chain");liveChainButton.setEnabled(chainEditorReady()||(!busy&&analysis.getSelectedId()!=8&&!stages.empty()&&chainUsable(selectedChain())&&std::any_of(stages.begin(),stages.end(),[](auto& s){return !s.bypass;})&&std::none_of(stages.begin(),stages.end(),[](auto& s){return !s.bypass&&s.path.endsWithIgnoreCase(".clap");})));
        compareChains.setButtonText("Measure linear A/B");compareChains.setEnabled(!busy&&(!chains[0].empty()||!chains[1].empty()));
        chainChoice.setEnabled(!busy||libraryEditorReady());stageChoice.setEnabled((!busy||libraryEditorReady())&&!stages.empty());
        if(analysis.getSelectedId()==8||(chainTarget()&&!sessionRunning))measure.setEnabled(!busy&&(analysis.getSelectedId()==8||!stages.empty()));
    }
    void addChainStage(){
        if(types.getSelectedId()<=0||queuedAddChain>=0||(busy&&(!libraryEditorReady()||sessionPending)))return;
        auto& stages=chains[selectedChain()];if(stages.size()>=6)return;
        if(libraryEditorReady()){
            queuedAddChain=selectedChain();
            closeSession();
            if(!sessionClosing){queuedAddChain=-1;status.setText("Cannot close plugin editor to add stage",dontSendNotification);refreshChain();}
            else status.setText("Saving plugin settings, then adding stage...",dontSendNotification);
            return;
        }
        auto key=pluginKey();auto stateSource=libraryStateDescription(key);auto params=overrides.find(key);
        if(clap()&&params!=overrides.end()&&!params->second.empty()){
            status.setText("Close the native CLAP editor to capture state before adding this plugin",dontSendNotification);return;
        }
        ChainStage stage{currentPath,types.getText(),types.getSelectedId()-1,File{},false};
        auto state=savedStates.find(key);
        if(state!=savedStates.end()&&state->second.existsAsFile()){
            if(stateDirectory.createDirectory().failed()){status.setText("Cannot create state directory",dontSendNotification);return;}
            stage.state=stateDirectory.getChildFile(Uuid().toString()+".chain-state");
            if(!state->second.copyFileTo(stage.state)){status.setText("Cannot copy chain state",dontSendNotification);return;}
            stage.revision=1;
        }
        stages.push_back(std::move(stage));invalidateChainResult();refreshChain();stageChoice.setSelectedId(static_cast<int>(stages.size()),dontSendNotification);refreshChain();
        status.setText("Plugin added to chain "+String(selectedChain()==0?"A":"B")+" | "+stateSource,dontSendNotification);diagnostic("CHAIN ADD STATE",stateSource);
    }
    void changeStage(bool remove){
        if(busy)return;auto& stages=chains[selectedChain()];int i=stageChoice.getSelectedId()-1;
        if(i<0||i>=static_cast<int>(stages.size()))return;
        if(remove){if(stages[i].state.existsAsFile())stages[i].state.deleteFile();stages.erase(stages.begin()+i);}
        else stages[i].bypass=!stages[i].bypass;
        invalidateChainResult();refreshChain();
    }
    void reorderStage(int delta){
        if(busy)return;auto& stages=chains[selectedChain()];int i=stageChoice.getSelectedId()-1,j=i+delta;
        if(i<0||j<0||i>=static_cast<int>(stages.size())||j>=static_cast<int>(stages.size()))return;
        std::swap(stages[i],stages[j]);invalidateChainResult();refreshChain();stageChoice.setSelectedId(j+1,dontSendNotification);refreshChain();
    }
    // Self-contained state snapshot. State bytes are embedded, not external paths.
    void saveChainFile(const File& file){
        auto root=std::make_unique<DynamicObject>();root->setProperty("version",1);Array<var> slots;int64 total=0;
        for(int c=0;c<2;++c){Array<var> rows;for(auto& s:chains[c]){
            if(s.stateFailed)throw std::runtime_error("Stage state failed; edit before saving");
            auto obj=std::make_unique<DynamicObject>();obj->setProperty("path",s.path);obj->setProperty("name",s.name);obj->setProperty("index",s.index);obj->setProperty("bypass",s.bypass);obj->setProperty("revision",s.revision);
            if(s.state!=File{}){MemoryBlock bytes;auto size=s.state.getSize();if(size<=0||size>64*1024*1024||total+size>64*1024*1024||!s.state.loadFileAsData(bytes))throw std::runtime_error("Unreadable or oversized chain state (64 MiB total limit)");total+=size;obj->setProperty("state",bytes.toBase64Encoding());}
            else obj->setProperty("state",String{});
            rows.add(var(obj.release()));
        }slots.add(var(rows));}root->setProperty("chains",var(slots));
        if(!file.replaceWithText(JSON::toString(var(root.release()))))throw std::runtime_error("Cannot save chains");
    }
    void loadChainFile(const File& file){
        if(file.getSize()<=0||file.getSize()>96*1024*1024)throw std::runtime_error("Invalid chain file size");
        auto root=JSON::parse(file.loadFileAsString());auto slotsValue=root.getProperty("chains",var{});auto* slots=slotsValue.getArray();
        if(static_cast<int>(root.getProperty("version",0))!=1||!slots||slots->size()!=2)throw std::runtime_error("Unsupported chain file");
        std::vector<ChainStage> next[2];std::vector<File> created;std::size_t total=0;
        try{for(int c=0;c<2;++c){auto* rows=(*slots)[c].getArray();if(!rows||rows->size()>6)throw std::runtime_error("Invalid chain stage list");
            for(auto& row:*rows){if(!row.isObject())throw std::runtime_error("Invalid chain stage");
                ChainStage s;s.path=row.getProperty("path",var{}).toString();s.name=row.getProperty("name",var{}).toString();s.index=static_cast<int>(row.getProperty("index",-1));s.bypass=static_cast<bool>(row.getProperty("bypass",false));s.revision=static_cast<int>(row.getProperty("revision",0));
                if(!File::isAbsolutePath(s.path)||!File(s.path).hasFileExtension("vst3;clap")||!File(s.path).exists()||s.name.isEmpty()||s.index<0||s.revision<0)throw std::runtime_error("Invalid or missing plugin in chain file");
                auto encoded=row.getProperty("state",var{}).toString();if(encoded.isNotEmpty()){MemoryBlock bytes;if(!bytes.fromBase64Encoding(encoded)||bytes.getSize()==0||bytes.getSize()>64*1024*1024-total)throw std::runtime_error("Invalid chain state");total+=bytes.getSize();s.state=stateDirectory.getChildFile(Uuid().toString()+".chain-state");created.push_back(s.state);if(stateDirectory.createDirectory().failed()||!s.state.replaceWithData(bytes.getData(),bytes.getSize()))throw std::runtime_error("Cannot restore chain state");}
                next[c].push_back(std::move(s));
            }
        }}catch(...){for(auto& x:created)x.deleteFile();throw;}
        for(int c=0;c<2;++c){for(auto& s:chains[c])if(s.state!=File{})s.state.deleteFile();chains[c]=std::move(next[c]);}
        invalidateChainResult();refreshChain();
    }
    void chooseChains(bool save){
        if(busy)return;
        chainChooser=std::make_unique<FileChooser>(save?"Save A/B chain configuration":"Load A/B chain configuration",File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("chains.opa-chain"),"*.opa-chain");
        chainChooser->launchAsync((save?FileBrowserComponent::saveMode|FileBrowserComponent::warnAboutOverwriting:FileBrowserComponent::openMode)|FileBrowserComponent::canSelectFiles,[safe=Component::SafePointer<MainView>(this),save](const FileChooser& fc){if(auto* self=safe.getComponent();self&&!self->busy){auto file=fc.getResult();if(file==File{})return;try{if(save){if(!file.hasFileExtension("opa-chain"))file=file.withFileExtension("opa-chain");self->saveChainFile(file);}else self->loadChainFile(file);self->status.setText(save?"Chain configuration saved":"Chains restored - click Measure",dontSendNotification);}catch(const std::exception& ex){self->status.setText("Chain file failed: "+String(ex.what()),dontSendNotification);}}});
    }
    void openLiveChain(){
        if(chainEditorReady()){sessionDir.getChildFile("raise").replaceWithText("show");return;}
        if(busy||sessionRunning||!liveChainButton.isEnabled())return;
        chainExit=ChainExit::none;
        int index=selectedChain();auto& stages=chains[index];sessionDir=stateDirectory.getChildFile(Uuid().toString());
        if(sessionDir.createDirectory().failed()){status.setText("Cannot create chain session directory",dontSendNotification);return;}
        StringArray args{"--chain-session-vst3"};args.addArray(settings());args.add(sessionDir.getFullPathName());
        for(auto& stage:stages)args.addArray(StringArray{"--stage",stage.path,String(stage.index),stageStatePath(stage),stage.bypass?"1":"0"});
        liveChain=true;liveChainIndex=index;sessionRunning=true;sessionReady=false;sessionPending=false;sessionClosing=false;lastRequest=0;clearResult();
        autoRefresh.setToggleState(false,dontSendNotification);
        launch("Opening persistent chain editors...",supervised("opa_probe",args,600000),605000,[this,index](Result r){
            bool saved=sessionReady&&sessionClosing&&r.code==0&&field(r.output,"chain_state_saved")=="1";auto& stages=chains[index];std::vector<std::pair<std::size_t,File>> next;
            if(saved){for(std::size_t i=0;i<stages.size();++i){if(stages[i].bypass)continue;auto source=sessionDir.getChildFile("stage-"+String(static_cast<int>(i))+".state");auto dest=stateDirectory.getChildFile(Uuid().toString()+".chain-state");if(!source.existsAsFile()||!source.copyFileTo(dest)){dest.deleteFile();saved=false;break;}next.emplace_back(i,dest);}}
            if(saved){for(auto& [i,file]:next){auto& s=stages[i];if(s.state!=File{})s.state.deleteFile();s.state=file;s.stateFailed=false;++s.revision;}}
            else for(auto& [i,file]:next)file.deleteFile();
            stopTimer();sessionDir.deleteRecursively();liveChain=false;sessionRunning=sessionReady=sessionPending=sessionClosing=false;driveMeters.setToggleState(false,dontSendNotification);autoRefresh.setToggleState(false,dontSendNotification);
            auto action=chainExit;chainExit=ChainExit::none;
            clearResult();refreshChain();refreshLayout();status.setText(saved?"Live chain settings saved - click Measure":"Live chain ended without saving; previous saved states retained",dontSendNotification);log.setText(r.output,false);
            if(saved){
                if(action==ChainExit::hide){chainsOpen=false;chainsButton.setToggleState(false,dontSendNotification);refreshLayout();status.setText("Chain saved and closed - individual plugin mode",dontSendNotification);}
                else if(action==ChainExit::nullTest){selectTab(8);status.setText("Live chain saved - configure and run Null test",dontSendNotification);}
                else if(action==ChainExit::savePreset)chooseChains(true);
            }else if(action!=ChainExit::none)status.setText("Live chain save failed - requested action cancelled; previous states retained",dontSendNotification);
        });startTimer(100);
    }
    void leaveLiveChain(ChainExit action){
        if(!chainEditorReady())return;
        chainExit=action;closeSession();if(!sessionClosing){chainExit=ChainExit::none;status.setText("Could not request live chain save - try Stop & save again",dontSendNotification);}
    }
    void editChainStage(){
        if(liveChain){leaveLiveChain(ChainExit::none);return;}
        if(stageEditing&&sessionReady&&!sessionClosing){editSelected();return;}
        if(busy||sessionRunning)return;
        int chain=selectedChain(),index=stageChoice.getSelectedId()-1;
        if(index<0||index>=static_cast<int>(chains[chain].size()))return;
        auto& stage=chains[chain][index];
        sessionDir=stateDirectory.getChildFile(Uuid().toString());
        if(sessionDir.createDirectory().failed()){status.setText("Cannot create stage editor directory",dontSendNotification);return;}
        stageEditorTitle="Chain "+String(chain==0?"A":"B")+" / Slot "+String(index+1)+" / "+stage.name;
        if(!sessionDir.getChildFile("title").replaceWithText(stageEditorTitle)){sessionDir.deleteRecursively();status.setText("Cannot write editor title",dontSendNotification);return;}
        const auto file=stateDirectory.getChildFile(Uuid().toString()+".chain-state");
        if(stage.state!=File{}&&(!stage.state.existsAsFile()||!stage.state.copyFileTo(file))){
            sessionDir.deleteRecursively();stage.stateFailed=true;invalidateChainResult();refreshChain();status.setText("Stage state missing or unreadable - remove and re-add stage",dontSendNotification);return;
        }
        const bool isClap=stage.path.endsWithIgnoreCase(".clap");
        StringArray args{isClap?"--session-clap":"--session-vst3",stage.path,String(stage.index),sessionDir.getFullPathName()};
        if(isClap){if(file.existsAsFile()){args.add("--state");args.add(file.getFullPathName());}args.add("--save-state");args.add(file.getFullPathName());}
        else args.add(file.getFullPathName());
        details.setText(stageEditorTitle,dontSendNotification);
        stageEditing=true;sessionRunning=true;sessionReady=false;sessionPending=false;sessionClosing=false;lastRequest=0;
        autoRefresh.setToggleState(false,dontSendNotification);invalidateChainResult();
        launch("Opening "+stageEditorTitle+"...",supervised(isClap?"opa_clap_probe":"opa_probe",args,workflowTest?20000:600000),workflowTest?25000:605000,
            [this,chain,index,file](Result r){
                auto wasReady=sessionReady||sessionDir.getChildFile("ready").existsAsFile();
                stopTimer();sessionRunning=false;sessionReady=false;sessionPending=false;sessionClosing=false;stageEditing=false;
                driveMeters.setToggleState(false,dontSendNotification);autoRefresh.setToggleState(false,dontSendNotification);sessionDir.deleteRecursively();
                auto& target=chains[chain][index];
                bool saved=wasReady&&r.code==0&&file.existsAsFile()&&field(r.output,"state_saved")=="1";
                if(saved){
                    if(target.state!=File{})target.state.deleteFile();
                    target.state=file;target.stateFailed=false;++target.revision;
                    status.setText(stageEditorTitle+" saved - measure again",dontSendNotification);
                    diagnostic("CHAIN STATE SAVED",stageEditorTitle+" | revision="+String(target.revision)+" | bytes="+String(file.getSize()));
                }else{
                    file.deleteFile();target.stateFailed=true;
                    status.setText(stageEditorTitle+" not saved - retry editor or remove stage. Measurement blocked.",dontSendNotification);
                    diagnostic("CHAIN STATE FAILED",stageEditorTitle+" | "+r.output);
                }
                details.setText(currentPath.isEmpty()?"Choose a plugin from the library":File(currentPath).getFileNameWithoutExtension()+"  |  "+(clap()?"CLAP":"VST3"),dontSendNotification);
                log.setText(r.output,false);refreshLayout();
                bool pending=measureAfterStageSave;measureAfterStageSave=false;if(pending&&saved)measureSelectedChain();
            });
        startTimer(100);
    }
    static std::filesystem::path nativePath(const File& f){return std::filesystem::u8path(f.getFullPathName().toStdString());}
    String nullDb(const opa::NullMetrics& m)const{
        if(m.referenceSilent)return m.perfect?"Silent":"N/A";
        if(m.perfect)return "Perfect";
        return String(m.relativeDb,2)+" dB";
    }
    void showNullResult(){
        try{
            bool stereo=!nullInput.right.empty();std::optional<opa::StereoNullSummary> summary;auto align=nullAlign.getToggleState(),match=nullMatch.getToggleState();
            if(stereo){summary=opa::compareStereoNull(nullInput,nullA,nullB,align,match);auto basis=nullBasis.getSelectedId()-1;nullResult=opa::compareNull(opa::nullBasis(nullInput,basis),opa::nullBasis(nullA,basis),opa::nullBasis(nullB,basis),align,match&&summary->gainValid,summary->gainValid?std::optional<double>(summary->gain):std::nullopt);}
            else nullResult=opa::compareNull(nullInput,nullA,nullB,align,match);
            auto& r=*nullResult;
            gain=nullDb(r.raw);thd=nullDb(r.aligned);thdn=nullDb(r.selected);
            latency=String(static_cast<int64>(nullB.latency)-static_cast<int64>(nullA.latency))+" samples";
            frequency=r.selected.perfect?"Silence":String(20*std::log10(std::max(1e-300,r.selected.peak)),2)+" dBFS";
            String raw=String(opa::nullMetricsText(nullInput,nullA,nullB,r));
            if(summary){std::ostringstream rows;rows<<std::setprecision(17);for(int i=0;i<4;++i)for(int mode=0;mode<3;++mode){auto m=mode==0?summary->raw[i]:mode==1?summary->aligned[i]:summary->selected[i];rows<<"stereo_null="<<i<<','<<mode<<','<<m.referenceRms<<','<<m.residualRms<<','<<m.peak<<','<<m.relativeDb<<','<<m.perfect<<','<<m.referenceSilent<<'\n';}raw+=String(rows.str());measurementMeta["null_basis"]=nullBasis.getText().toStdString();measurementMeta["gain_matching_method"]="linked stereo";}
            String plotData;for(auto& q:r.spectrum)plotData+="spectrum="+String(q.hz,8)+","+String(q.dbfs,8)+"\n";
            tonePlot.load(plotData);tonePlot.setMode(11);
            valid=true;measurementMeta["analysis"]="Null test";measurementMeta["plugin"]=nullDescription.toStdString();
            measurementMeta["type"]="Null comparison";
            measurementMeta["sample_rate_hz"]=std::to_string(nullInput.rate);
            lastTables=opa::measurementTables(raw.toStdString(),measurementMeta);
            lastCsv=lastTables.empty()?String{}:String(lastTables.front().csv);
            setSource(nullDescription+(stereo?" | Stereo "+nullBasis.getText():" | Mono")+" | B gain fit: "+String(r.gainFactor,8)+(r.matchingEnabled?" (applied)":" (not applied)"));
            if(summary){String values="Stereo null | L "+nullDb(summary->selected[0])+" | R "+nullDb(summary->selected[1])+" | M "+nullDb(summary->selected[2])+" | S "+nullDb(summary->selected[3]);status.setText(values,dontSendNotification);}else status.setText(r.selected.perfect?"Perfect sample null":r.selected.referenceSilent?"Reference silent - relative error undefined":"Null test complete",dontSendNotification);
            diagnostic("NULL RESULT",nullDescription+"\n"+String(opa::nullMetricsText(nullInput,nullA,nullB,r)).upToFirstOccurrenceOf("null_spectrum=",false,false));
            setBusy(false);repaint();
        }catch(const std::exception& e){nullResult.reset();valid=false;status.setText(String(e.what()),dontSendNotification);diagnostic("NULL ERROR",String(e.what()));}
    }
    void renderNullChain(int outputIndex){
        int index=outputIndex==1&&nullRepeat.getToggleState()?0:outputIndex;
        const auto& stages=chains[index];bool isClap=!stages.empty()&&stages.front().path.endsWithIgnoreCase(".clap");
        auto output=nullDir.getChildFile(outputIndex==0?"a.bin":"b.bin");
        StringArray args{"--mixed-chain-capture"};
        args.addArray(settings());args.add(nullDir.getChildFile("input.bin").getFullPathName());args.add(output.getFullPathName());
        for(auto& stage:stages)args.addArray(StringArray{"--stage",stage.path,String(stage.index),stageStatePath(stage),stage.bypass?"1":"0"});
        if(!isClap&&showMeasureEditors.getToggleState())args.add("--show-measurement-editors");
        launch("Rendering chain "+String(outputIndex==0?"A":"B")+"...",supervised("opa_probe",args,120000),125000,
            [this,outputIndex,output](Result r){
                try{
                    if(r.code!=0||field(r.output,"capture_end")!="1")throw std::runtime_error("Chain capture failed - see Logs");
                    auto data=opa::readNullAudio(nativePath(output));
                    if(outputIndex==0){nullA=std::move(data);renderNullChain(1);}
                    else{nullB=std::move(data);nullRendering=false;nullDir.deleteRecursively();showNullResult();}
                }catch(const std::exception& e){nullRendering=false;nullDir.deleteRecursively();status.setText(String(e.what()),dontSendNotification);diagnostic("NULL ERROR",String(e.what()));}
            });
    }
    void buildNullInput(opa::ProcessSpec spec,double peak){
            if(nullSignal.getSelectedId()==7){
                if(!importedWav.existsAsFile())throw std::runtime_error("Choose a WAV file first");
                juce::AudioFormatManager formats;formats.registerBasicFormats();
                std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(importedWav));
                auto channels=nullChannels.getSelectedId()==2?2u:1u;
                if(!reader||reader->numChannels!=channels||reader->sampleRate!=spec.sampleRate||reader->lengthInSamples<=0||
                   reader->lengthInSamples>static_cast<int64>(spec.sampleRate*10))
                    throw std::runtime_error("WAV channel count must match Mono/Stereo, sample rate must match, max 10 seconds");
                int count=static_cast<int>(reader->lengthInSamples);
                juce::AudioBuffer<float> buffer(static_cast<int>(channels),count);
                if(!reader->read(&buffer,0,count,0,true,channels==2))throw std::runtime_error("WAV read failed");
                nullInput={static_cast<unsigned>(spec.sampleRate),0,std::vector<double>(count+static_cast<int>(spec.sampleRate*.25))};
                for(int i=0;i<count;++i)nullInput.samples[i]=buffer.getSample(0,i);
                if(channels==2){nullInput.right.resize(nullInput.samples.size());for(int i=0;i<count;++i)nullInput.right[i]=buffer.getSample(1,i);}
            }else nullInput=opa::makeNullSignal(spec,peak,toneFrequency.getSelectedId(),static_cast<opa::NullSignal>(nullSignal.getSelectedId()-1),nullDuration.getSelectedId());
            if(nullSignal.getSelectedId()!=7&&nullChannels.getSelectedId()==2)opa::makeStereoNullSignal(nullInput,nullInput.samples.size()-static_cast<std::size_t>(spec.sampleRate*.25));
    }
    void startNull(){
        if(busy||sessionRunning||nullRendering)return;
        if(!chainUsable(0)||(!nullRepeat.getToggleState()&&!chainUsable(1))){clearResult();status.setText("Chain state was not saved - edit or remove failed stage",dontSendNotification);return;}
        if(chains[0].empty()&&(chains[1].empty()||nullRepeat.getToggleState())){status.setText("Add a plugin to Chain A or B first",dontSendNotification);return;}
        clearResult();
        try{
            captureMetadata(false);measurementMeta.erase("state_source");nullResult.reset();
            measurementMeta["signal"]=nullSignal.getText().toStdString();
            measurementMeta["duration_seconds"]=std::to_string(nullDuration.getSelectedId());
            measurementMeta["repeat_chain_a"]=nullRepeat.getToggleState()?"1":"0";
            if(nullSignal.getSelectedId()==7){measurementMeta["input_file"]=importedWav.getFileName().toStdString();measurementMeta.erase("requested_peak_dbfs");measurementMeta.erase("duration_seconds");}
            opa::ProcessSpec spec{static_cast<double>(rate.getSelectedId()),static_cast<std::size_t>(block.getSelectedId())};
            auto peak=std::pow(10.,(level.getSelectedId()-101)/20.);
            buildNullInput(spec,peak);
            measurementMeta["null_channels"]=nullInput.right.empty()?"1":"2";
            auto describe=[&](int i){String s;for(auto& stage:chains[i]){if(s.isNotEmpty())s+=" > ";s+=stageLabel(stage);}return s.isEmpty()?String("Dry"):s;};
            nullDescription="A: "+describe(0)+" | B: "+(nullRepeat.getToggleState()?"REPEAT A (B ignored) | ":"")+describe(nullRepeat.getToggleState()?0:1);
            nullDir=stateDirectory.getChildFile("null-"+Uuid().toString());
            if(nullDir.createDirectory().failed())throw std::runtime_error("Cannot create capture directory");
            opa::writeNullAudio(nativePath(nullDir.getChildFile("input.bin")),nullInput);
            nullRendering=true;renderNullChain(0);
        }catch(const std::exception& e){nullRendering=false;nullDir.deleteRecursively();status.setText(String(e.what()),dontSendNotification);diagnostic("NULL ERROR",String(e.what()));}
    }
    void exportNullAudio(){
        if(!nullResult)return;
        nullChooser=std::make_unique<FileChooser>("Choose folder for null test WAVs",File::getSpecialLocation(File::userDocumentsDirectory),"*");
        nullChooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectDirectories,
            [safe=Component::SafePointer<MainView>(this)](const FileChooser& fc){
                auto* self=safe.getComponent();if(!self||!self->nullResult||self->busy)return;
                auto parent=fc.getResult();if(parent==File{})return;
                try{
                    auto dir=parent.getNonexistentChildFile(self->hardwareMode()?"OPA-hardware-null":"OPA-null-test","",false);
                    if(dir.createDirectory().failed())throw std::runtime_error("Cannot create export folder");
                    auto& r=*self->nullResult;auto rate=self->nullInput.rate;
                    auto write=[&](const String& name,std::span<const double> samples){opa::writeFloatWav(nativePath(dir.getChildFile(name)),rate,samples);};
                    if(!self->nullInput.right.empty()){
                        auto stereoWrite=[&](const String& name,const opa::NullAudio& x){opa::writeFloatWav(nativePath(dir.getChildFile(name)),rate,x.samples,x.right);};
                        stereoWrite("input.wav",self->nullInput);stereoWrite(self->hardwareMode()?"hardware-A-raw.wav":"chain-A-raw.wav",self->nullA);stereoWrite(self->hardwareMode()?"hardware-B-raw.wav":"chain-B-raw.wav",self->nullB);
                        auto align=self->nullAlign.getToggleState();auto sum=opa::compareStereoNull(self->nullInput,self->nullA,self->nullB,align,self->nullMatch.getToggleState());double factor=self->nullMatch.getToggleState()&&sum.gainValid?sum.gain:1.;auto n=self->nullInput.samples.size();auto ao=align?self->nullA.latency:0,bo=align?self->nullB.latency:0;
                        std::vector<double> l(n),rr(n);auto pair=[&](const String& name,auto fn){for(std::size_t i=0;i<n;++i){l[i]=fn(self->nullA.samples,self->nullB.samples,i);rr[i]=fn(self->nullA.right,self->nullB.right,i);}opa::writeFloatWav(nativePath(dir.getChildFile(name)),rate,l,rr);};
                        pair(self->hardwareMode()?"hardware-A-selected.wav":"chain-A-selected.wav",[&](auto& a,auto&,auto i){return a[i+ao];});pair(self->hardwareMode()?"hardware-B-selected-unscaled.wav":"chain-B-selected-unscaled.wav",[&](auto&,auto& b,auto i){return b[i+bo];});pair(self->hardwareMode()?"hardware-B-selected.wav":"chain-B-selected.wav",[&](auto&,auto& b,auto i){return factor*b[i+bo];});pair("residual-selected.wav",[&](auto& a,auto& b,auto i){return a[i+ao]-factor*b[i+bo];});pair("residual-raw.wav",[](auto& a,auto& b,auto i){return a[i]-b[i];});
                    }else{
                    write("input.wav",self->nullInput.samples);write(self->hardwareMode()?"hardware-A-raw.wav":"chain-A-raw.wav",self->nullA.samples);write(self->hardwareMode()?"hardware-B-raw.wav":"chain-B-raw.wav",self->nullB.samples);
                    write(self->hardwareMode()?"hardware-A-selected.wav":"chain-A-selected.wav",r.a);write(self->hardwareMode()?"hardware-B-selected-unscaled.wav":"chain-B-selected-unscaled.wav",r.b);write("residual-selected.wav",r.residual);
                    std::vector<double> scaled=r.b;if(r.matchingEnabled)for(auto& v:scaled)v*=r.gainFactor;write(self->hardwareMode()?"hardware-B-selected.wav":"chain-B-selected.wav",scaled);
                    std::vector<double> raw(self->nullInput.samples.size());for(std::size_t i=0;i<raw.size();++i)raw[i]=self->nullA.samples[i]-self->nullB.samples[i];write("residual-raw.wav",raw);}
                    for(auto& table:self->lastTables)if(!dir.getChildFile(String(table.id)+".csv").replaceWithText(String::charToString(0xfeff)+String(table.csv),false,false,"\r\n"))throw std::runtime_error("CSV write failed");
                    self->status.setText("WAVs and CSV saved",dontSendNotification);dir.revealToUser();
                }catch(const std::exception& e){self->status.setText(String(e.what()),dontSendNotification);}
            });
    }
    void measureChain(int index,bool thenB){
        auto& stages=chains[index];if(stages.empty())return;
        bool isClap=stages.front().path.endsWithIgnoreCase(".clap");
        String name=index==0?"Chain A":"Chain B";
        StringArray args{"--mixed-chain-linear"};args.addArray(settings());if(linearMethod.getSelectedId()==3)args.add("broadband");else if(linearMethod.getSelectedId()==1)args.add("steady");
        String description;
        for(auto& stage:stages){
            args.addArray(StringArray{"--stage",stage.path,String(stage.index),stageStatePath(stage),stage.bypass?"1":"0"});
            if(description.isNotEmpty())description+=" > ";description+=stageLabel(stage);
        }
        if(!isClap&&showMeasureEditors.getToggleState())args.add("--show-measurement-editors");
        captureMetadata(false);measurementMeta.erase("state_source");measurementMeta["type"]=name.toStdString();measurementMeta["plugin"]=description.toStdString();
        measurementMeta["format"]="Serial chain";
        launch("Measuring "+name+"...",supervised("opa_probe",args,120000),125000,
            [this,index,thenB,name,description](Result r){
                handleResponse(std::move(r));
                if(!valid){status.setText(name+" failed - see Logs",dontSendNotification);return;}
                setSource(name+" | "+description);
                if(thenB){plot.hold(name+" | "+description);measureChain(1,false);}
                else status.setText(index==1&&!chains[0].empty()?"Chain A held; Chain B current. CSV exports current chain.":"Chain measurement complete",dontSendNotification);
            });
    }
    void measureSelectedChain(){
        if(busy||sessionRunning)return;
        int index=selectedChain();auto& stages=chains[index];if(stages.empty()||!chainUsable(index)){clearResult();status.setText("Selected chain empty or state unavailable",dontSendNotification);return;}
        if(analysis.getSelectedId()==8){startNull();return;}
        clearResult();captureMetadata(false);measurementMeta.erase("state_source");
        int mode=analysis.getSelectedId();bool lin=mode==2;StringArray args{lin?"--mixed-chain-linear":"--mixed-chain-tone"};args.addArray(settings());
        if(lin&&linearMethod.getSelectedId()==1)args.add("steady");if(lin&&linearMethod.getSelectedId()==3)args.add("broadband");
        if(extendedScope())appendScope(args);if(mode==3)appendSweep(args);if(mode==4)appendDynamics(args);if(mode==5)args.add("aliasing");if(mode==6)args.add("hammerstein");if(mode==7)args.add("performance");if(mode==9)appendImd(args);if(mode==10)args.add(stereoMethod.getSelectedId()==1?"stereo-broadband":"stereo");if(mode==11)appendNoise(args);if(mode==12)appendReverb(args);
        String name=index==0?"Chain A":"Chain B",description;
        for(auto& stage:stages){args.addArray(StringArray{"--stage",stage.path,String(stage.index),stageStatePath(stage),stage.bypass?"1":"0"});if(description.isNotEmpty())description+=" > ";description+=stageLabel(stage);}
        if(showMeasureEditors.getToggleState())args.add("--show-measurement-editors");
        measurementMeta["type"]=name.toStdString();measurementMeta["plugin"]=description.toStdString();measurementMeta["format"]="Serial chain";measurementMeta["chain_slot"]=index==0?"A":"B";
        bool progressive=mode==9&&imdRun.getSelectedId()!=1;
        if(progressive){offlineImdDir=stateDirectory.getChildFile("imd-"+Uuid().toString());if(offlineImdDir.createDirectory().failed()){offlineImdDir=File{};status.setText("Cannot create IMD progress directory",dontSendNotification);return;}offlineImdSeen=imdRendered=-1;offlineImdSnapshot.clear();offlineImdFinalAt=imdLastPaint=0;offlineImdProgressAt=Time::getMillisecondCounterHiRes();args.add("--imd-progress-dir");args.add(offlineImdDir.getFullPathName());}
        int timeout=mode==3||progressive?540000:mode==4?300000:120000;
        launch("Measuring "+name+"...",supervised("opa_probe",args,timeout),timeout+5000,[this,mode,name,description](Result r){
            if(mode==2)handleResponse(std::move(r));else if(mode==3)handleSweep(std::move(r));else if(mode==4)handleDynamics(std::move(r));else if(mode==10)handleStereo(std::move(r));else if(mode>=6)handleAdvanced(std::move(r),mode);else handleMeasurement(std::move(r));
            if(valid)setSource(name+" | "+description);
        });
    }
    void compareBoth(){
        if(busy||chains[0].empty()&&chains[1].empty())return;
        if(!chainUsable(0)||!chainUsable(1)){clearResult();status.setText("Chain state was not saved - edit or remove failed stage",dontSendNotification);return;}
        editorFailure.clear();analysis.setSelectedId(2,dontSendNotification);clearResult();plot.clearHold();refreshLayout();
        if(!chains[0].empty())measureChain(0,!chains[1].empty());else measureChain(1,false);
    }
    void setBusy(bool b) {
        bool changed=busy!=b;busy=b;cancelWork.setButtonText(softCancelAt>0?"Force stop":sessionRunning&&sessionReady&&!sessionPending&&!sessionClosing?"Stop editor":"Cancel");cancelWork.setEnabled(b&&!cancelRequested&&workerCancel!=File{});for(auto* c:std::initializer_list<Component*>{&imdPreset,&imdRun,&imdLow,&imdHigh,&imdRatio,&imdStrategy,&imdResolution,&imdStep,&imdStart,&imdStop,&imdSpacing})c->setEnabled(!b||((libraryEditorReady()||chainEditorReady())&&!sessionPending));showMeasureEditors.setEnabled(!b);validationButton.setEnabled(!b);deepButton.setEnabled(!b&&!sessionRunning&&(hardwareMode()?(hardwareWindow&&!hardwareWindow->isVisible()&&hardwareWindow->view().canMeasure()&&hardwareArm.getToggleState()):(!chainTarget()&&types.getSelectedId()>0)));resumeButton.setEnabled(!b&&!hardwareMode()&&!sessionRunning&&!chainTarget()&&types.getSelectedId()>0);replicaButton.setEnabled(!b&&!hardwareMode()&&!sessionRunning&&!chainTarget()&&types.getSelectedId()>0); discover.setEnabled(!b);browse.setEnabled(!b);reference.setEnabled(!b);
        list.setEnabled(!b||(sessionRunning&&sessionReady&&!sessionClosing&&!stageEditing&&!liveChain&&!sessionPending));search.setEnabled(!b||(libraryEditorReady()&&!sessionPending));types.setEnabled(!b&&types.getNumItems()>1);
        for(auto* tab:{&linearTab,&harmonicTab,&scopeTab,&dynamicsTab,&aliasTab,&sweepTab,&hammerTab,&perfTab,&nullTab,&imdTab,&stereoTab,&noiseTab,&reverbTab})tab->setEnabled(!b||(sessionReady&&!sessionPending&&!sessionClosing&&!stageEditing));
        for(auto* c:{&analysis,&rate,&block,&fftSize,&level,&toneFrequency,&stepHigh,&stepDuration})c->setEnabled(!b);
        inspect.setEnabled(!b&&currentPath.isNotEmpty());measure.setEnabled(!b&&types.getSelectedId()>0);
        editPlugin.setButtonText(sessionReady?"Show plugin UI":"Open plugin UI");
        editPlugin.setEnabled((!b&&types.getSelectedId()>0)||(sessionReady&&!sessionClosing));resetSettings.setEnabled(!b&&types.getSelectedId()>0);
        paramChoice.setEnabled(!b&&!parameters.empty());paramValue.setEnabled(!b&&!parameters.empty());
        applyParam.setEnabled(!b&&paramChoice.getSelectedId()>0);
        exportCsv.setEnabled(lastCsv.isNotEmpty()||spectrogramPlot.hasData());spectrogramPng.setEnabled(spectrogramPlot.hasData());
        savePreset.setEnabled(!b&&types.getSelectedId()>0);loadPreset.setEnabled(!b&&types.getSelectedId()>0);
        driveMeters.setEnabled(sessionRunning&&!sessionClosing&&sessionDir.getChildFile("ready").existsAsFile());
        chainsButton.setEnabled(!b||chainEditorReady());chainsButton.setButtonText(liveChain?"Save & close chains":"Chains");
        closeEditor.setButtonText(liveChain?"Save & stop chain":"Close plugin UI");closeEditor.setEnabled(sessionRunning&&!sessionClosing);autoRefresh.setEnabled(sessionRunning&&!sessionClosing&&!stageEditing&&analysis.getSelectedId()<=2&&!extendedScope()&&(!linear()||linearMethod.getSelectedId()!=1));
        if(!autoRefresh.isEnabled())autoRefresh.setToggleState(false,dontSendNotification);
        genericParams.setEnabled(!b&&types.getSelectedId()>0&&clap());
        if(sessionRunning&&!sessionClosing){
            bool ready=sessionDir.getChildFile("ready").existsAsFile();
            measure.setEnabled(ready&&!sessionPending);reference.setEnabled(false);
            for(auto* c:{&analysis,&rate,&block,&fftSize,&level,&toneFrequency,&stepHigh,&stepDuration})c->setEnabled(!sessionPending);
        }
        refreshChain();
        if(stageEditing){measure.setEnabled(sessionReady&&!sessionClosing&&!sessionPending&&analysis.getSelectedId()!=8);autoRefresh.setEnabled(false);editPlugin.setEnabled(false);for(auto* c:{&rate,&block,&fftSize,&level,&toneFrequency})c->setEnabled(false);}
        if(liveChain){measure.setButtonText("Measure live chain");measure.setEnabled(chainEditorReady());editPlugin.setEnabled(false);autoRefresh.setEnabled(false);autoRefresh.setToggleState(false,dontSendNotification);analysis.setEnabled(false);}
        else if(stageEditing)measure.setButtonText("Save & measure chain");
        else if(chainTarget()&&!sessionRunning&&analysis.getSelectedId()!=8){measure.setButtonText(selectedChain()==0?"Measure chain A":"Measure chain B");measure.setEnabled(!b&&!chains[selectedChain()].empty());}
        else measure.setButtonText(analysis.getSelectedId()==8?"Null test":"Measure plugin");
        if(analysis.getSelectedId()==8){measure.setEnabled(!b&&(!chains[0].empty()||!chains[1].empty()));reference.setEnabled(false);}
        linearMethod.setEnabled(!b||((libraryEditorReady()||chainEditorReady())&&!sessionPending));stereoMethod.setEnabled(!b||((libraryEditorReady()||chainEditorReady())&&!sessionPending));
        for(auto* control:std::initializer_list<Component*>{&sweepKind,&sweepDensity,&sweepBasis,&sweepStart,&sweepStop,&spectrogramCurve,&spectrogramDuration,&spectrogramFft,&spectrogramOverlap,&spectrogramChannel,&mapDensity,&mapLow,&mapHigh,&mapStep,&scopeShape,&scopeCycles,&scopeChannel,&toneView,&dynamicsRun,&dynamicLow,&dynamicHigh,&dynamicSettle,&dynamicUp,&dynamicDown,&dynamicChannel,&noiseMode,&noiseAverages,&noiseChannel,&noiseSettle,&noiseFft,&reverbDuration,&reverbSettle,&reverbChannel,&reverbExcitation})control->setEnabled(!b||((libraryEditorReady()||chainEditorReady())&&!sessionPending));
        nullChannels.setEnabled(!b);nullBasis.setEnabled(!b&&nullChannels.getSelectedId()==2);nullSignal.setEnabled(!b);nullDuration.setEnabled(!b);nullImport.setEnabled(!b);nullAlign.setEnabled(!b);nullMatch.setEnabled(!b);nullRepeat.setEnabled(!b);nullExport.setEnabled(!b&&nullResult.has_value()&&valid);
        hardwareTarget.setEnabled(!b&&(!hardwareWindow||!hardwareWindow->view().isRunning()));hardwareButton.setEnabled(!b);hardwareArm.setVisible(hardwareMode());hardwareRaw.setVisible(hardwareMode());
        if(hardwareMode()){
            bool ready=!b&&hardwareWindow&&!hardwareWindow->isVisible()&&hardwareWindow->view().canMeasure();
            hardwareArm.setEnabled(ready);if(!b&&!ready)disarmHardware();
            bool hwNull=analysis.getSelectedId()==8;
            measure.setButtonText(hwNull?(hardwareNullAReady?"Capture B":"Capture A"):"Measure hardware");measure.setEnabled(ready&&hardwareArm.getToggleState());
            if(hwNull){nullRepeat.setVisible(false);nullAlign.setEnabled(!b&&!hardwareNullAReady);nullMatch.setEnabled(!b&&!hardwareNullAReady);nullChannels.setEnabled(!b&&!hardwareNullAReady);nullSignal.setEnabled(!b&&!hardwareNullAReady);nullDuration.setEnabled(!b&&!hardwareNullAReady);nullImport.setEnabled(!b&&!hardwareNullAReady);level.setEnabled(!b&&!hardwareNullAReady);toneFrequency.setEnabled(!b&&!hardwareNullAReady);hardwareNullReset.setEnabled(!b&&(hardwareNullAReady||valid));}cancelWork.setEnabled(b&&hardwareWindow&&(hardwareWindow->view().isRunning()||bool(hardwareDeep)));
            hammerTab.setEnabled(!b);perfTab.setEnabled(false);stereoTab.setEnabled(!b&&hardwareWindow&&hardwareWindow->view().stereoEnabled());
            for(auto* control:std::initializer_list<Component*>{&list,&search,&types,&chainsButton,&reference,&inspect,&editPlugin,&closeEditor,&savePreset,&loadPreset,&resetSettings,&genericParams,&paramChoice,&paramValue,&applyParam,&rate,&block,&linearMethod,&driveMeters,&autoRefresh})control->setEnabled(false);
            hardwareRaw.setEnabled(!hwNull&&!b&&valid&&hardwareWindow&&hardwareWindow->view().hasRaw());hardwareRaw.setVisible(!hwNull);
        }
        if(changed)uiTrace("BUSY CHANGE");
    }
    void rebuildLibrary(){
        filtering=true;paths.clear();auto needle=search.getText().trim();
        std::vector<String> sorted;for(auto& p:allPaths)if(needle.isEmpty()||p.containsIgnoreCase(needle))sorted.push_back(p);
        std::sort(sorted.begin(),sorted.end(),[](const String& a,const String& b){auto cmp=File(a).getFileName().compareIgnoreCase(File(b).getFileName());return cmp==0?a.compareIgnoreCase(b)<0:cmp<0;});
        for(auto& p:sorted)paths.add(p);
        list.updateContent();auto row=paths.indexOf(currentPath);
        if(row>=0)list.selectRow(row);else list.deselectAllRows();
        list.repaint();filtering=false;
        heading.setText("PLUGIN LIBRARY ("+String(paths.size())+")",dontSendNotification);
    }
    void addPath(String p) {
        if(p.isEmpty()||allPaths.contains(p))return;
        allPaths.add(p);rebuildLibrary();
    }
    void setSource(String name){sourceLabel.setText(name,dontSendNotification);}
    void refreshLayout(){updateView();resized();repaint();}
    void selectTab(int id,bool scope=false){
        if(hardwareMode()&&(!hardwareTabSupported(id)||busy))return;
        if(hardwareMode()&&hardwareNullAReady&&id!=8)clearResult();
        if(hardwareMode())disarmHardware();
        if(liveChain&&id==8){leaveLiveChain(ChainExit::nullTest);return;}
        if(busy&&(!sessionReady||sessionPending||sessionClosing))return;
        if(analysis.getSelectedId()!=id){if(id==10||analysis.getSelectedId()==10||id==3||analysis.getSelectedId()==3)plot.clearHold();analysis.setSelectedId(id,dontSendNotification);clearResult();}
        if(id==8&&!hardwareMode()){chainsOpen=true;chainsButton.setToggleState(true,dontSendNotification);}
        if(id==1){if(extendedScope()!=scope)clearResult();toneView.setSelectedId(scope?5:1,dontSendNotification);}
        if(id==5&&toneFrequency.getSelectedId()<5000)toneFrequency.setSelectedId(10000,dontSendNotification);
        refreshLayout();
        if(hardwareMode()){status.setText("Hardware: arm and click Measure",dontSendNotification);setBusy(busy);return;}
        if(id<=2||id==5){
            if(sessionRunning)requestSession();
            else if(types.getSelectedId()>0||chainTarget())startMeasurement(false);
        }else status.setText(id==8?"Choose A or B, add selected plugin, then run Null test":"Click Measure to run this analysis",dontSendNotification);
        setBusy(busy);
    }
    void clearResult(){hardwareNullAReady=false;hardwareNullRoute.clear();hardwareRaw.setEnabled(false);reverbPlot.clear();reverbRaw.setEnabled(false);reverbWav.setEnabled(false);reverbPath.clear(dontSendNotification);reverbPath.setEnabled(false);irLatency.setEnabled(false);noisePlot.clear();dynamicPlot.clear();scopePlot.clear();imdPairPlot.clear();distortionMapPlot.clear();spectrogramPlot.clear();spectrogramPng.setEnabled(false);for(auto& channel:frequencyCurves)for(auto& points:channel)points.clear();for(auto& path:stereoPoints)path.clear();nullResult.reset();nullExport.setEnabled(false);setSource("No measurement yet");lastCsv.clear();lastTables.clear();exportCsv.setEnabled(false);valid=false;gain=thd=thdn=latency=frequency=noValue;plot.clear();tonePlot.clear();repaint();}
    bool linear()const{return analysis.getSelectedId()==2;}
    StringArray settings()const{return {String(rate.getSelectedId()),String(block.getSelectedId()),String(noiseSelected()?noiseFft.getSelectedId():fftSize.getSelectedId()),String(level.getSelectedId()-101),String(toneFrequency.getSelectedId())};}
    void captureMetadata(bool ref){
        setSource(ref?"INTERNAL REFERENCE - not the selected plugin":types.getText()+"  |  "+(clap()?"CLAP":"VST3"));
        measurementMeta={{"plugin",ref?"Internal reference gain":currentPath.toStdString()},
            {"type",ref?"Reference":types.getText().toStdString()},
            {"analysis",analysis.getText().toStdString()},
            {"sample_rate_hz",std::to_string(rate.getSelectedId())},{"block_samples",std::to_string(block.getSelectedId())},
            {"fft_samples",std::to_string(noiseSelected()?noiseFft.getSelectedId():fftSize.getSelectedId())},{"requested_peak_dbfs",std::to_string(level.getSelectedId()-101)},
            {"requested_tone_hz",std::to_string(toneFrequency.getSelectedId())},
            {"created_at",Time::getCurrentTime().toISO8601(true).toStdString()}};
        if(!ref)measurementMeta["state_source"]=(sessionRunning?String("Live editor settings"):libraryStateDescription(pluginKey())).toStdString();
        if(analysis.getSelectedId()==9){measurementMeta["imd_preset"]=imdPreset.getText().toStdString();measurementMeta["imd_test"]=imdRun.getText().toStdString();if(imdRun.getSelectedId()!=1){measurementMeta["imd_sweep_strategy"]=imdStrategy.getText().toStdString();measurementMeta["imd_start_hz"]=imdStart.getText().toStdString();measurementMeta["imd_stop_hz"]=imdStop.getText().toStdString();measurementMeta["imd_divisions_per_octave"]=std::to_string(imdResolution.getSelectedId());measurementMeta["imd_spacing_hz"]=imdSpacing.getText().toStdString();measurementMeta["imd_level_step_db"]=std::to_string(imdStep.getSelectedId());}}
        if(analysis.getSelectedId()==4&&!extendedDynamics()){
            measurementMeta["dynamics_low_dbfs"]="-36";
            measurementMeta["dynamics_high_dbfs"]=std::to_string(stepHigh.getSelectedId()-101);
            measurementMeta["dynamics_hold_seconds"]=std::to_string(stepDuration.getSelectedId());
        }
    }
    void recordResult(const String& output){
        auto type=measurementMeta.find("type");if(type!=measurementMeta.end())setSource(type->second=="Reference"?"INTERNAL REFERENCE - not the selected plugin":String(type->second)+"  |  "+(measurementMeta.contains("format")?String(measurementMeta["format"]):String(clap()?"CLAP":"VST3")));
        if(auto state=measurementMeta.find("state_source");state!=measurementMeta.end())setSource(sourceLabel.getText()+" | "+String(state->second));
        lastTables=opa::measurementTables(output.toStdString(),measurementMeta);
        lastCsv=lastTables.empty()?String{}:String::fromUTF8(lastTables.front().csv.c_str());
        exportCsv.setEnabled(lastCsv.isNotEmpty());
    }
    void saveCsvTable(const opa::CsvTable& table){
        auto snapshot=String::fromUTF8(table.csv.c_str());
        auto filename="measurement-"+String(table.id)+".csv";
        exportChooser=std::make_unique<FileChooser>("Export "+String(table.label),File::getSpecialLocation(File::userDocumentsDirectory).getChildFile(filename),"*.csv");
        exportChooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
            [safe=Component::SafePointer<MainView>(this),snapshot](const FileChooser& fc){
                if(auto* self=safe.getComponent()){
                    auto file=fc.getResult();if(file==File{})return;
                    if(!file.hasFileExtension("csv"))file=file.withFileExtension("csv");
                    // UTF-8 BOM helps Windows spreadsheet software choose the right encoding.
                    self->status.setText(file.replaceWithText(String::charToString(0xfeff)+snapshot,false,false,"\r\n")?"CSV saved":"CSV export failed",dontSendNotification);
                }
            });
    }
    void exportSpectrogram(bool png){
        auto snapshot=spectrogramPlot.data();if(!snapshot)return;
        auto image=png?spectrogramPlot.fullResolutionImage():Image{};
        auto ext=png?String("png"):String("csv");
        exportChooser=std::make_unique<FileChooser>(png?"Export full-resolution linear-frequency spectrogram":"Export all measured FFT cells",File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("spectrogram."+ext),"*."+ext);
        exportChooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,
            [safe=Component::SafePointer<MainView>(this),snapshot,image,ext,png](const FileChooser& fc){
                if(auto* self=safe.getComponent()){
                    auto file=fc.getResult();if(file==File{})return;if(!file.hasFileExtension(ext))file=file.withFileExtension(ext);
                    try{
                        if(png){FileOutputStream stream(file);if(!stream.openedOk()||!stream.setPosition(0)||!stream.truncate().wasOk()||!PNGImageFormat().writeImageToStream(image,stream))throw std::runtime_error("PNG write failed");}
                        else{std::ofstream stream(std::filesystem::u8path(file.getFullPathName().toStdString()),std::ios::binary|std::ios::trunc);opa::writeSpectrogramCsv(*snapshot,stream);stream.close();if(!stream)throw std::runtime_error("CSV close failed");}
                        self->status.setText(png?"Full-resolution PNG saved":"All measured FFT cells exported",dontSendNotification);
                    }catch(const std::exception& e){self->status.setText("Export failed: "+String(e.what()),dontSendNotification);}
                }
            });
    }
    void exportMeasurement(){
        if(spectrogramSelected()&&spectrogramPlot.hasData()){
            PopupMenu menu;menu.addItem(1,"Full FFT matrix (CSV)");menu.addItem(2,"Test settings and summary");
            auto tables=lastTables;
            menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&exportCsv),[safe=Component::SafePointer<MainView>(this),tables=std::move(tables)](int result){
                if(auto* self=safe.getComponent()){if(result==1)self->exportSpectrogram(false);else if(result==2&&!tables.empty())self->saveCsvTable(tables.back());}
            });return;
        }
        if(lastTables.empty())return;
        PopupMenu menu;
        // Capture the exact measurement when the menu opens: auto-refresh may update later.
        auto tables=lastTables;
        for(std::size_t i=0;i<tables.size();++i)menu.addItem(static_cast<int>(i+1),String(tables[i].label));
        menu.showMenuAsync(PopupMenu::Options().withTargetComponent(&exportCsv),
            [safe=Component::SafePointer<MainView>(this),tables=std::move(tables)](int result){
                if(auto* self=safe.getComponent();self&&result>0&&result<=static_cast<int>(tables.size()))
                    self->saveCsvTable(tables[static_cast<std::size_t>(result)-1]);
            });
    }
    void handleResponse(Result r){
        log.setText(r.code==0?"Linear response measured. Green: current. Colored traces: held measurements. Scroll to zoom; drag to pan; double-click to reset. Raw phase includes plugin latency.":r.output,false);
        std::vector<PlotPoint> points;
        if(r.code==0&&field(r.output,"response_version")=="1"&&field(r.output,"response_end")=="1"){
            for(auto& line:StringArray::fromLines(r.output)){
                if(!line.startsWith("point="))continue;
                auto parts=StringArray::fromTokens(line.substring(6),",","");
                if(parts.size()!=4)continue;
                PlotPoint p{parts[0].getDoubleValue(),parts[1].getDoubleValue(),parts[2].getDoubleValue(),parts[3].getDoubleValue()};
                if(p.hz>0&&std::isfinite(p.hz)&&std::isfinite(p.db)&&std::isfinite(p.phase)&&std::isfinite(p.unwrapped))points.push_back(p);
            }
        }
        if(points.size()<2){clearResult();log.setText(r.output,false);status.setText("Response measurement failed (status "+String(r.code)+")",dontSendNotification);return;}
        latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
        auto it=std::min_element(points.begin(),points.end(),[](auto& a,auto& b){return std::abs(a.hz-1000)<std::abs(b.hz-1000);});
        gain=String(it->db,3)+" dB";thd=thdn="N/A";valid=true;
        auto span=std::minmax_element(points.begin(),points.end(),[](const auto& a,const auto& b){return a.db<b.db;});
        auto spanDb=span.second->db-span.first->db;
        auto method=field(r.output,"response_method");
        measurementMeta["response_method"]=method.toStdString();
        diagnostic("LINEAR RESULT",String(method)+" | plotted span="+String(spanDb,3)+" dB | gain near 100 Hz="+field(r.output,"response_gain_near_100_db")+" | 1 kHz="+field(r.output,"response_gain_near_1000_db")+" | 10 kHz="+field(r.output,"response_gain_near_10000_db"));
        plot.setData(std::move(points));recordResult(r.output);status.setText(editorFailure.isEmpty()?(method=="broadband"?"Live broadband":method=="stepped_sine"?"Stepped sine":"Impulse")+String(" complete | span ")+String(spanDb,2)+" dB":"Measured without editor - "+editorFailure,dontSendNotification);repaint();
    }
    void showStereoPath(){
        const int selected=stereoPath.getSelectedId();
        int a=selected-1,b=-1;
        if(selected==9){a=0;b=3;}else if(selected==10){a=4;b=7;}else if(selected==11){a=1;b=2;}else if(selected==12){a=5;b=6;}
        if(a<0||a>=8)return;
        stereoFirst.setVisible(b>=0);stereoSecond.setVisible(b>=0);stereoOpacity.setVisible(b>=0);stereoOpacityLabel.setVisible(b>=0);
        stereoFirst.setButtonText("Show "+stereoName(a));if(b>=0)stereoSecond.setButtonText("Show "+stereoName(b));
        stereoOpacity.setEnabled(b>=0&&stereoFirst.getToggleState()&&stereoSecond.getToggleState());
        auto pointsFor=[&](int id){
            auto points=stereoPoints[static_cast<std::size_t>(id)];
            if(phaseView.getSelectedId()!=1)points.erase(std::remove_if(points.begin(),points.end(),[](const auto& p){return p.db<=-240.;}),points.end());
            return points;
        };
        if(b<0)plot.setData(pointsFor(a));
        else plot.setComparison(stereoName(a),pointsFor(a),stereoFirst.getToggleState(),stereoName(b),pointsFor(b),stereoSecond.getToggleState());
        auto gainAt=[&](int id){auto& points=stereoPoints[static_cast<std::size_t>(id)];if(points.empty())return String("--");auto it=std::min_element(points.begin(),points.end(),[](auto& x,auto& y){return std::abs(x.hz-1000)<std::abs(y.hz-1000);});return String(it->db,2)+" dB";};
        if(valid){gain=b<0?gainAt(a):gainAt(a)+" / "+gainAt(b);diagnostic("STEREO VIEW",stereoPath.getText()+" | 1 kHz "+gain);}
        repaint();
    }
    void handleStereo(Result r){
        for(auto& path:stereoPoints)path.clear();
        if(r.code==0&&field(r.output,"stereo_version")=="1"&&field(r.output,"stereo_end")=="1"){
            for(auto& line:StringArray::fromLines(r.output)){
                if(!line.startsWith("stereo_point="))continue;
                auto parts=StringArray::fromTokens(line.substring(13),",","");
                if(parts.size()!=8)continue;
                auto id=parts[0].getIntValue();
                if(id<0||id>=8)continue;
                PlotPoint p{parts[1].getDoubleValue(),parts[2].getDoubleValue(),parts[3].getDoubleValue(),parts[4].getDoubleValue()};
                if(p.hz>0&&std::isfinite(p.hz)&&std::isfinite(p.db)&&std::isfinite(p.phase)&&std::isfinite(p.unwrapped))stereoPoints[static_cast<std::size_t>(id)].push_back(p);
            }
        }
        if(std::any_of(stereoPoints.begin(),stereoPoints.end(),[](auto& p){return p.size()<2;})){
            String reason=r.code!=0?"Stereo worker failed (exit "+String(r.code)+")":field(r.output,"stereo_end")!="1"?"Incomplete stereo response (missing end marker)":"Incomplete stereo path data";
            String counts;for(auto& path:stereoPoints)counts+=" "+String(static_cast<int>(path.size()));
            diagnostic("STEREO INVALID",reason+" | bytes="+String(r.output.getNumBytesAsUTF8())+" | path counts:"+counts);
            clearResult();log.setText(reason+"\n"+r.output.substring(0,4096),false);status.setText(reason+" - see Logs",dontSendNotification);return;
        }
        latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
        thd=thdn="N/A";valid=true;measurementMeta["stereo_path_order"]="L->L,R->L,L->R,R->R,M->M,S->M,M->S,S->S";
        String counts;for(auto& path:stereoPoints)counts+=" "+String(static_cast<int>(path.size()));
        diagnostic("STEREO RESULT","bytes="+String(r.output.getNumBytesAsUTF8())+" | path counts:"+counts);
                auto method=field(r.output,"stereo_method");measurementMeta["stereo_method"]=method.toStdString();
        for(int id=0;id<8;++id){
            const auto& points=stereoPoints[static_cast<std::size_t>(id)];
            String detail=stereoName(id);
            for(double hz:{100.,1000.,10000.}){auto it=std::min_element(points.begin(),points.end(),[&](auto& a,auto& b){return std::abs(a.hz-hz)<std::abs(b.hz-hz);});detail+=" | "+String(hz,0)+" Hz: "+String(it->db,3)+" dB";}
            diagnostic("STEREO PATH",detail);
        }
        recordResult(r.output);showStereoPath();log.setText(method=="direct_broadband"?"Direct broadband L/R and M/S excitation; peak per driven physical channel. Nonlinear responses are stimulus-dependent.":"Signed impulse transfer matrix; M/S paths derived from linear matrix. Phase below -240 dB is undefined.",false);
        status.setText(method=="direct_broadband"?"Stereo broadband complete":"Stereo impulse complete",dontSendNotification);repaint();
    }
    void updateView(){
        bool nullMode=analysis.getSelectedId()==8,imdMode=analysis.getSelectedId()==9,stereoMode=analysis.getSelectedId()==10;
        bool lin=linear(), sweep=analysis.getSelectedId()==3, dyn=analysis.getSelectedId()==4, alias=analysis.getSelectedId()==5, hammer=analysis.getSelectedId()==6, perf=analysis.getSelectedId()==7;
        linearTab.setToggleState(lin,dontSendNotification);
        harmonicTab.setToggleState(analysis.getSelectedId()==1&&toneView.getSelectedId()<=2,dontSendNotification);
        scopeTab.setToggleState(analysis.getSelectedId()==1&&toneView.getSelectedId()>=3,dontSendNotification);
        dynamicsTab.setToggleState(dyn,dontSendNotification);aliasTab.setToggleState(alias,dontSendNotification);sweepTab.setToggleState(sweep,dontSendNotification);
        hammerTab.setToggleState(hammer,dontSendNotification);perfTab.setToggleState(perf,dontSendNotification);nullTab.setToggleState(nullMode,dontSendNotification);imdTab.setToggleState(imdMode,dontSendNotification);stereoTab.setToggleState(stereoMode,dontSendNotification);noiseTab.setToggleState(noiseSelected(),dontSendNotification);reverbTab.setToggleState(reverbSelected(),dontSendNotification);
        if(imdMode){
            auto run=imdRun.getSelectedId();auto view=imdView.getSelectedId();
            if(run==1&&(view<1||view>2))imdView.setSelectedId(1,dontSendNotification);
            if(run==2&&view!=3)imdView.setSelectedId(3,dontSendNotification);
            if(run==3&&view!=4)imdView.setSelectedId(4,dontSendNotification);
            if(run>=4&&(view<5||view>7))imdView.setSelectedId(5,dontSendNotification);
            for(int id=1;id<=7;++id)imdView.setItemEnabled(id,run==1?id<=2:run==2?id==3:run==3?id==4:id>=5);
        }
        bool pairMap=pairMapSelected();
        bool freqSweep=imdMode&&imdRun.getSelectedId()>=3&&!pairMap;
        int strategy=freqSweep?imdStrategy.getSelectedId():1;
        bool anchors=imdMode&&!pairMap&&strategy<=2,low=anchors||(imdMode&&!pairMap&&strategy==3),high=anchors||(imdMode&&!pairMap&&strategy==4);
        imdPreset.setVisible(anchors);imdRun.setVisible(imdMode);imdView.setVisible(imdMode);
        imdLow.setVisible(low);imdLowLabel.setVisible(low);imdHigh.setVisible(high);imdHighLabel.setVisible(high);
        imdRatio.setVisible(imdMode);imdRatioLabel.setVisible(imdMode);
        imdStrategy.setVisible(freqSweep);
        for(auto* c:std::initializer_list<Component*>{&imdStart,&imdStop,&imdStartLabel,&imdStopLabel,&imdResolution})c->setVisible(pairMap||(freqSweep&&strategy!=1));
        imdSpacing.setVisible(freqSweep&&strategy==5);imdSpacingLabel.setVisible(freqSweep&&strategy==5);
        imdStep.setVisible(imdMode&&(imdRun.getSelectedId()==2||imdRun.getSelectedId()==4));imdPairFloor.setVisible(pairMap);imdPairTop.setVisible(pairMap);imdPairPlot.setVisible(pairMap);if(pairMap)updatePairDisplay();
        for(auto* c:std::initializer_list<Component*>{&nullSignal,&nullDuration,&nullChannels,&nullBasis,&nullAlign,&nullMatch,&nullRepeat,&nullImport,&nullExport})c->setVisible(nullMode);
        nullRepeat.setVisible(nullMode&&!hardwareMode());hardwareNullReset.setVisible(nullMode&&hardwareMode());
        bool fs=frequencySweepSelected(),sp=spectrogramSelected(),dm=distortionMapSelected(),sc=extendedScope(),ed=extendedDynamics(),nz=noiseSelected(),rv=reverbSelected();
        reverbPlot.setVisible(rv);for(auto* control:std::initializer_list<Component*>{&reverbDuration,&reverbSettle,&reverbChannel,&reverbView,&reverbBand,&reverbFloor,&reverbRaw,&reverbZoom,&reverbExcitation,&reverbPath,&reverbWav,&irNormalize,&irTrim,&irLatency})control->setVisible(rv);
        noisePlot.setVisible(nz);for(auto* control:std::initializer_list<Component*>{&noiseMode,&noiseAverages,&noiseChannel,&noiseSettle,&noiseView,&noiseFloor,&noiseFft})control->setVisible(nz);
        dynamicPlot.setVisible(ed);dynamicsRun.setVisible(dyn);for(auto* control:std::initializer_list<Component*>{&dynamicView,&dynamicLow,&dynamicHigh,&dynamicSettle,&dynamicUp,&dynamicDown,&dynamicChannel})control->setVisible(ed);
        scopePlot.setVisible(sc);for(auto* control:std::initializer_list<Component*>{&scopeShape,&scopeCycles,&scopeChannel,&scopeDelay,&scopeReset})control->setVisible(sc);scopeInput.setVisible(sc&&toneView.getSelectedId()==5);scopeOutput.setVisible(sc&&toneView.getSelectedId()==5);if(sc)updateScopeDisplay();
        distortionMapPlot.setVisible(dm);spectrogramPlot.setVisible(sp);plot.setVisible(lin||stereoMode||fs);tonePlot.setVisible(!lin&&!stereoMode&&!fs&&!sp&&!dm&&!pairMap&&!sc&&!ed&&!nz&&!rv);if(!fs){plot.setFrequencyMetric({},-200);plot.setMode(phaseView.getSelectedId()-1);}else{plot.setMode(0);plot.setFrequencyMetric(sweepMetric.getText(),-static_cast<double>(sweepFloor.getSelectedId()));}
        sweepKind.setVisible(sweep);for(auto* control:std::initializer_list<Component*>{&sweepDensity,&sweepBasis})control->setVisible(fs);sweepMetric.setVisible(fs||dm);sweepFloor.setVisible(fs||sp||dm);sweepStart.setVisible(fs||sp||dm);sweepStop.setVisible(fs||sp||dm);for(auto* control:std::initializer_list<Component*>{&spectrogramCurve,&spectrogramDuration,&spectrogramFft,&spectrogramOverlap,&spectrogramAxis,&spectrogramPng,&spectrogramReset})control->setVisible(sp);spectrogramChannel.setVisible(sp||dm);spectrogramTop.setVisible(sp||dm);for(auto* control:std::initializer_list<Component*>{&mapDensity,&mapLow,&mapHigh,&mapStep})control->setVisible(dm);phaseView.setVisible(lin||stereoMode);linearMethod.setVisible(lin);stereoPath.setVisible(stereoMode);stereoMethod.setVisible(stereoMode);plot.setStereoScale(stereoMode);stereoFirst.setVisible(stereoMode&&stereoPath.getSelectedId()>=9);stereoSecond.setVisible(stereoMode&&stereoPath.getSelectedId()>=9);stereoOpacity.setVisible(stereoMode&&stereoPath.getSelectedId()>=9);stereoOpacityLabel.setVisible(stereoMode&&stereoPath.getSelectedId()>=9);
        analysis.setVisible(false);types.setVisible(!hardwareMode()&&types.getNumItems()>1);
        hardwareArm.setVisible(hardwareMode());hardwareRaw.setVisible(hardwareMode());editPlugin.setVisible(!hardwareMode());closeEditor.setVisible(!hardwareMode());driveMeters.setVisible(!hardwareMode());autoRefresh.setVisible(!hardwareMode());
        for(auto* c:std::initializer_list<Component*>{&chainChoice,&stageChoice,&chainSummary,&addStage,&bypassStage,&removeStage,&compareChains,&editStage,&moveStageUp,&moveStageDown,&saveChains,&loadChains,&liveChainButton})c->setVisible(chainsOpen);
        inspect.setVisible(advancedOpen);reference.setVisible(advancedOpen);showMeasureEditors.setVisible(advancedOpen);
        log.setVisible(advancedOpen);
        genericParams.setVisible(advancedOpen&&clap());paramChoice.setVisible(advancedOpen&&clap());paramValue.setVisible(advancedOpen&&clap());applyParam.setVisible(advancedOpen&&clap());
        resetSettings.setVisible(advancedOpen);rate.setVisible(true);level.setVisible(!dm&&!ed&&(!nz||noiseMode.getSelectedId()==2));
        block.setVisible(advancedOpen);fftSize.setVisible(!nz&&!rv&&(advancedOpen||dm||pairMap));toneFrequency.setVisible(!rv&&(nz?noiseMode.getSelectedId()!=1:ed||(!sp&&!dm&&((!lin&&!dyn&&!hammer&&!perf&&!imdMode)||advancedOpen))));
        hold.setVisible(lin||(fs&&sweepBasis.getSelectedId()==1));clearHold.setVisible(lin||fs);zoom.setVisible(lin||stereoMode||fs);
        toneView.setVisible(!stereoMode&&!lin&&!sweep&&!dyn&&!alias&&!hammer&&!perf&&!nullMode&&!imdMode&&!nz&&!rv);
        dynamicsView.setVisible(dyn&&!ed);stepHigh.setVisible(dyn&&!ed);stepDuration.setVisible(dyn&&!ed);
        tonePlot.setMode(imdMode?(imdView.getSelectedId()==1?0:imdView.getSelectedId()==2?12:imdView.getSelectedId()==3?13:imdView.getSelectedId()==4?14:imdView.getSelectedId()+10):nullMode?11:perf?10:hammer?9:alias?8:dyn?4+dynamicsView.getSelectedId():sweep?4:toneView.getSelectedId()-1);
    }
    String pluginKey()const{return currentPath+"\n"+String(types.getSelectedId());}
    void choosePreset(bool saving){
        if(hardwareMode()||busy||types.getSelectedId()<=0)return;
        auto key=pluginKey();
        auto path=currentPath;auto type=types.getText();
        int index=types.getSelectedId();
        presetChooser=std::make_unique<FileChooser>(saving?"Save plugin preset":"Load plugin preset",
            File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("plugin.opa-preset"),"*.opa-preset");
        auto flags=saving?FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting:
                          FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles;
        presetChooser->launchAsync(flags,[safe=Component::SafePointer<MainView>(this),saving,key,path,type,index](const FileChooser& fc){
            auto* self=safe.getComponent();if(!self)return;auto file=fc.getResult();if(file==File{})return;
            if(self->busy||self->pluginKey()!=key){self->status.setText("Plugin selection changed",dontSendNotification);return;}
            try{
                if(saving){
                    auto root=var(new DynamicObject());
                    auto* obj=root.getDynamicObject();
                    obj->setProperty("version",1);obj->setProperty("path",path);obj->setProperty("type",type);obj->setProperty("index",index);
                    auto it=self->savedStates.find(key);
                    bool has=it!=self->savedStates.end()&&it->second.existsAsFile();
                    MemoryBlock bytes;
                    if(has&&(it->second.getSize()>64*1024*1024||!it->second.loadFileAsData(bytes)))throw std::runtime_error("Cannot read state");
                    obj->setProperty("hasState",has);obj->setProperty("state",bytes.toBase64Encoding());
                    Array<var> params;
                    auto ov=self->overrides.find(key);
                    if(ov!=self->overrides.end())for(auto& [id,value]:ov->second){
                        auto entry=var(new DynamicObject());entry.getDynamicObject()->setProperty("id",id);
                        entry.getDynamicObject()->setProperty("value",value);params.add(entry);
                    }
                    if(!has&&params.isEmpty())throw std::runtime_error("Edit and close the plugin before saving");
                    obj->setProperty("params",var(params));
                    if(!file.hasFileExtension("opa-preset"))file=file.withFileExtension("opa-preset");
                    if(!file.replaceWithText(JSON::toString(root)))throw std::runtime_error("Preset write failed");
                }else{
                    if(!file.existsAsFile()||file.getSize()>96*1024*1024)throw std::runtime_error("Invalid preset size");
                    auto root=JSON::parse(file.loadFileAsString());auto* obj=root.getDynamicObject();
                    if(!obj||static_cast<int>(obj->getProperty("version"))!=1||
                       obj->getProperty("path").toString()!=path||obj->getProperty("type").toString()!=type||
                       static_cast<int>(obj->getProperty("index"))!=index)throw std::runtime_error("Preset does not match selected plugin path/type");
                    auto has=static_cast<bool>(obj->getProperty("hasState"));
                    MemoryBlock bytes;
                    if(has&&(!bytes.fromBase64Encoding(obj->getProperty("state").toString())||bytes.getSize()>64*1024*1024))
                        throw std::runtime_error("Invalid preset state");
                    auto paramsVar=obj->getProperty("params");auto* params=paramsVar.getArray();
                    if(!params||params->size()>1024)throw std::runtime_error("Invalid preset parameters");
                    std::map<String,String> newOverrides;
                    for(auto& item:*params){
                        auto* entry=item.getDynamicObject();if(!entry||!self->clap())throw std::runtime_error("Invalid parameter entry");
                        auto id=entry->getProperty("id").toString(),value=entry->getProperty("value").toString();
                        if(id.isEmpty()||!id.containsOnly("0123456789")||id.length()>10||!opa::csvNumber(value.toStdString()))
                            throw std::runtime_error("Invalid parameter data");
                        newOverrides[id]=value;
                    }
                    if(!has&&newOverrides.empty())throw std::runtime_error("Empty preset");
                    File newState;
                    if(has){
                        if(self->stateDirectory.createDirectory().failed())throw std::runtime_error("Cannot create session directory");
                        newState=self->stateDirectory.getChildFile(Uuid().toString()+".state");
                        if(!newState.replaceWithData(bytes.getData(),bytes.getSize()))throw std::runtime_error("Cannot stage preset state");
                    }
                    auto old=self->savedStates.find(key);
                    if(old!=self->savedStates.end()){old->second.deleteFile();self->savedStates.erase(old);}
                    if(has)self->savedStates[key]=newState;
                    self->overrides[key]=std::move(newOverrides);
                    self->clearParams();self->clearResult();
                }
                self->status.setText(saving?"Preset saved":"Preset loaded; measure to apply",dontSendNotification);
            }catch(const std::exception& e){self->status.setText(String::fromUTF8(e.what()),dontSendNotification);}
        });
    }
    void clearParams(){parameters.clear();paramChoice.clear();paramValue.clear();setBusy(busy);}
    String libraryStateDescription(const String& key)const{
        auto state=savedStates.find(key);
        const bool has=state!=savedStates.end()&&state->second.existsAsFile();
        const bool lost=failedLibraryStates.contains(key)||(state!=savedStates.end()&&!has);
        auto params=overrides.find(key);
        const bool hasOverrides=params!=overrides.end()&&!params->second.empty();
        if(has)return lost?"Last saved settings (recent edits not saved)":"Saved settings";
        if(hasOverrides)return lost?"Defaults + saved CLAP parameters (recent edits not saved)":"Defaults + saved CLAP parameters";
        return lost?"Defaults (recent settings unavailable)":"Plugin defaults";
    }
    void appendPluginSettings(StringArray& args){
        auto key=pluginKey();
        auto state=savedStates.find(key);
        if(state!=savedStates.end()&&state->second.existsAsFile()){args.add("--state");args.add(state->second.getFullPathName());}
        if(clap()){
            auto it=overrides.find(key);
            if(it!=overrides.end())for(auto& [id,value]:it->second){args.add("--param");args.add(id);args.add(value);}
        }
    }
    void startReplicaValidation(){
        if(busy||hardwareMode()||sessionRunning||chainTarget()||types.getSelectedId()<=0)return;
        auto key=pluginKey();auto safe=Component::SafePointer<MainView>(this);
        exportChooser=std::make_unique<FileChooser>("Choose a captured -input.wav from a completed dataset",File::getSpecialLocation(File::userDocumentsDirectory),"*.wav");
        exportChooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[safe,key](const FileChooser& fc){
            auto* self=safe.getComponent();if(!self||self->busy||self->pluginKey()!=key||self->hardwareMode()||self->sessionRunning)return;
            auto input=fc.getResult();if(!input.existsAsFile())return;
            auto folder=input.getParentDirectory().getNonexistentChildFile("replica-validation","",false);
            StringArray args{self->clap()?"--validate-clap":"--validate-vst3",self->currentPath,String(self->types.getSelectedId()-1)};
            args.addArray(self->settings());args.add(input.getFullPathName());args.add(folder.getFullPathName());self->appendPluginSettings(args);
            self->launch("Replaying captured stimulus against selected replica...",supervised(self->tool(),args,120000),125000,[safe,folder](Result r){
                if(auto* v=safe.getComponent()){
                    bool ok=r.code==0&&field(r.output,"replica_end")=="1"&&folder.getChildFile("COMPLETE").existsAsFile();
                    v->log.setText(r.output.substring(0,16384),false);
                    v->status.setText(ok?"Replica comparison complete | worst aligned RMS error "+field(r.output,"replica_aligned_worst_rms"):"Replica comparison failed - see Logs",dontSendNotification);
                    if(ok)folder.revealToUser();
                }
            });
        });
    }
    void hardwareDeepFailed(String why){
        hardwareDeep.reset();hardwareDeepSignal=hardwareDeepAnalysis=0;disarmHardware();setBusy(false);
        status.setText("Hardware Deep Capture incomplete: "+why,dontSendNotification);
    }
    void advanceHardwareDeep(){
        if(hardwareDeepClosing||!hardwareDeep||!hardwareWindow)return;
        auto safe=Component::SafePointer<MainView>(this);
        try{
            auto& view=hardwareWindow->view();
            if(!view.canMeasure()||!hardwareDeep->matches(view.spec(),view.route().toStdString(),view.deepCalibration(),view.stereoEnabled()))throw std::runtime_error("Hardware route or calibration changed");
            auto next=[safe]{MessageManager::callAsync([safe]{if(auto* self=safe.getComponent())self->advanceHardwareDeep();});};
            if(hardwareDeepSignal<3){
                auto signal=hardwareDeep->stimulus(hardwareDeepSignal);
                status.setText("Hardware Deep Capture setting "+String(static_cast<int>(hardwareDeep->completed()+1))+" | signal "+String(static_cast<int>(hardwareDeepSignal+1))+" / 3",dontSendNotification);
                view.startNullCapture(signal,[safe,next](bool ok,opa::NullAudio,String msg){
                    if(auto* self=safe.getComponent();self&&!self->hardwareDeepClosing&&self->hardwareDeep){
                        if(!ok){self->hardwareDeepFailed(msg);return;}
                        try{self->hardwareDeep->append(self->hardwareWindow->view().deepRaw());++self->hardwareDeepSignal;next();}
                        catch(const std::exception& e){self->hardwareDeepFailed(String::fromUTF8(e.what()));}
                    }
                });setBusy(busy);return;
            }
            auto plan=hardwareDeep->analysisPlan();
            if(hardwareDeepAnalysis<plan.size()){
                auto job=plan[hardwareDeepAnalysis];
                if(job.stereoOnly&&!view.stereoEnabled()){
                    hardwareDeep->appendAnalysis(job,{},false);++hardwareDeepAnalysis;next();return;
                }
                status.setText("Hardware Deep Capture analysis "+String(static_cast<int>(hardwareDeepAnalysis+1))+" / "+String(static_cast<int>(plan.size()))+" | "+String(job.id),dontSendNotification);
                view.startMeasurement(job.settings,job.linear,[safe,next,job](bool ok,String wire,String msg){
                    if(auto* self=safe.getComponent();self&&!self->hardwareDeepClosing&&self->hardwareDeep){
                        if(!ok){self->hardwareDeepFailed(msg);return;}
                        try{self->hardwareDeep->appendAnalysis(job,wire.toStdString(),true);++self->hardwareDeepAnalysis;next();}
                        catch(const std::exception& e){self->hardwareDeepFailed(String::fromUTF8(e.what()));}
                    }
                });setBusy(busy);return;
            }
            auto complete=hardwareDeep->finishPoint();auto folder=hardwareDeep->folder();auto count=hardwareDeep->completed(),total=hardwareDeep->total();
            if(complete)hardwareDeep.reset();
            disarmHardware();setBusy(false);
            status.setText(complete?"Hardware Deep Capture complete":("Setting "+String(static_cast<int>(count))+" / "+String(static_cast<int>(total))+" saved. Adjust hardware, re-arm and click Deep Capture."),dontSendNotification);
            if(complete)File(String::fromUTF8(opa::deepUtf8(folder).c_str())).revealToUser();
        }catch(const std::exception& e){hardwareDeepFailed(String::fromUTF8(e.what()));}
    }
    // Separate each modal transition from the preceding callback. In JUCE 8 the
    // auto-deleted AlertWindow and the FileChooser's platform implementation can
    // still be alive while their completion callbacks are running.
    void chooseDeepDatasetFolder(String title,std::function<void(File)> done){
        auto safe=Component::SafePointer<MainView>(this);
        MessageManager::callAsync([safe,title,done=std::move(done)]()mutable{
            auto* v=safe.getComponent();if(!v||v->busy||v->deepChooser)return;
            // Avoid the Windows native chooser's cross-thread modal owner in this
            // two-dialog workflow. Use the same JUCE-managed picker on both OSes.
            auto initial=v->workflowTest?v->stateDirectory:File::getSpecialLocation(File::userDocumentsDirectory);
            v->deepChooser=std::make_unique<DeepFolderPicker>(title,initial,v);
            v->status.setText("Choose or create the parent folder for the dataset",dontSendNotification);
            v->deepChooser->dialog->centreWithDefaultSize(v);
            v->uiTrace("DEEP DIALOG","opening folder picker | "+v->uiInputState());
            v->deepChooser->dialog->enterModalState(true,ModalCallbackFunction::create([safe,done=std::move(done)](int result)mutable{
                auto* view=safe.getComponent();if(!view||!view->deepChooser)return;
                auto parent=result==1?view->deepChooser->browser->getSelectedFile(0):File{};
                MessageManager::callAsync([safe,parent,result,done=std::move(done)]()mutable{
                    auto* self=safe.getComponent();if(!self)return;
                    self->deepChooser.reset();
                    self->uiTrace("DEEP DIALOG","folder picker released | "+self->uiInputState());
                    if(self->busy)return;
                    if(result!=1){self->status.setText("Deep Capture cancelled",dontSendNotification);self->setBusy(false);return;}
                    if(parent==File{}||(parent.exists()&&!parent.isDirectory())){
                        self->status.setText("Choose a folder, not an existing file",dontSendNotification);return;
                    }
                    // Create a typed parent only after explicit confirmation; the
                    // capture worker still creates the unique dataset subfolder.
                    auto created=parent.createDirectory();
                    if(created.failed()||!parent.isDirectory()){
                        self->status.setText("Cannot create folder: "+created.getErrorMessage(),dontSendNotification);
                        self->diagnostic("DEEP DESTINATION ERROR",parent.getFullPathName()+" | "+created.getErrorMessage());return;
                    }
                    done(parent);
                });
            }),false);
        });
    }
    void startHardwareDeep(){
        if(busy||deepChooser||!hardwareWindow||hardwareWindow->isVisible()||!hardwareArm.getToggleState())return;
        auto& view=hardwareWindow->view();if(!view.canMeasure()||hardwareArmedRoute!=view.route()){syncHardware();return;}
        auto safe=Component::SafePointer<MainView>(this);bool existing=bool(hardwareDeep);
        auto* dialog=new AlertWindow("Hardware Deep Capture",existing?"Enter the next actual knob/switch positions. No output until confirmed.":"Enter device identity and actual knob/switch positions. Fixed 2-second sweep, multitone and pink validation at the current level. Optional core analyses add real-time captures. Each manual point requires re-arming.",MessageBoxIconType::NoIcon,this);
        if(!existing){
            dialog->addTextEditor("device","","Hardware name");
            dialog->addTextEditor("count","1","Number of manual settings (1-16)");
            dialog->addComboBox("profile",StringArray{"Raw audio only","Raw + core hardware analyses"},"Profile");
            dialog->getComboBoxComponent("profile")->setSelectedItemIndex(0,dontSendNotification);
        }
        dialog->addTextEditor("controls","","Control positions / switches / notes");
        dialog->addButton(existing?"Capture setting":"Choose folder",1,KeyPress(KeyPress::returnKey));
        dialog->addButton("Cancel",0,KeyPress(KeyPress::escapeKey));
        if(existing)dialog->addButton("Abandon dataset",2);
        dialog->enterModalState(true,ModalCallbackFunction::create([safe,dialog,existing](int result){
            auto* self=safe.getComponent();if(!self||self->busy)return;
            if(result==2&&existing){self->hardwareDeepFailed("remaining settings abandoned");return;}if(result!=1)return;
            auto controls=dialog->getTextEditorContents("controls").trim();
            if(controls.isEmpty()){self->status.setText("Enter actual hardware control positions",dontSendNotification);return;}
            auto start=[safe,controls]{
                auto* v=safe.getComponent();if(!v||v->busy||!v->hardwareDeep||!v->hardwareWindow||!v->hardwareArm.getToggleState())return;
                try{
                    auto& hw=v->hardwareWindow->view();
                    if(v->hardwareArmedRoute!=hw.route()||!v->hardwareDeep->matches(hw.spec(),hw.route().toStdString(),hw.deepCalibration(),hw.stereoEnabled()))throw std::runtime_error("Route/calibration changed");
                    v->hardwareDeep->begin(controls.toStdString());v->hardwareDeepSignal=v->hardwareDeepAnalysis=0;
                    v->clearResult();v->disarmHardware();v->setBusy(true);v->advanceHardwareDeep();
                }catch(const std::exception& e){v->hardwareDeepFailed(String::fromUTF8(e.what()));}
            };
            if(existing){start();return;}
            auto device=dialog->getTextEditorContents("device").trim(),countText=dialog->getTextEditorContents("count").trim();
            bool core=dialog->getComboBoxComponent("profile")->getSelectedItemIndex()==1;
            if(device.isEmpty()||countText.isEmpty()||!countText.containsOnly("0123456789")||countText.getIntValue()<1||countText.getIntValue()>16||(core&&countText.getIntValue()>4)){
                self->status.setText("Enter device name and 1-16 raw or 1-4 core settings",dontSendNotification);return;
            }
            auto count=countText.getIntValue(),db=self->level.getSelectedId()-101;
            self->chooseDeepDatasetFolder("Choose parent folder for hardware dataset",[safe,device,count,core,db,start](File parent){
                auto* v=safe.getComponent();if(!v||v->busy||!v->hardwareMode()||!v->hardwareWindow||!v->hardwareArm.getToggleState()||!parent.isDirectory())return;
                try{
                    auto& hw=v->hardwareWindow->view();if(!hw.canMeasure()||v->hardwareArmedRoute!=hw.route())throw std::runtime_error("Re-arm calibrated hardware");
                    auto folder=parent.getNonexistentChildFile("OPA-hardware-deep","",false);
                    v->hardwareDeep=std::make_unique<opa::HardwareDeepDataset>(std::filesystem::u8path(folder.getFullPathName().toStdString()),hw.spec(),hw.route().toStdString(),device.toStdString(),hw.deepCalibration(),hw.calibrationDelay(),hw.rightCalibrationDelay(),hw.stereoEnabled(),db,count,core,OPA_APP_VERSION);
                    start();
                }catch(const std::exception& e){v->hardwareDeepFailed(String::fromUTF8(e.what()));}
            });
        }),true);
    }
    struct DeepDialogPlan{
        String id,values;
        StringArray options,engine;
        opa::DeepMatrixPlan parsed;
        int timeoutMinutes=360;
    };
    struct DeepParameterPanel final:Component{
        ComboBox parameter,parameter2,oversampling;
        TextEditor values,values2,levels,training,seconds,rates,oversamplingValues,reference,engine;
        ToggleButton extendedBandwidth{"Extended bandwidth (up to 40 kHz)"};
        std::array<Label,12> labels;
        Label summary;
        DeepParameterPanel(const StringArray& choices,const String& inputLevel,const StringArray& engineSettings){
            parameter.addItemList(choices,1);
            auto secondChoices=choices;secondChoices.set(0,"No second control");
            parameter2.addItemList(secondChoices,1);
            secondChoices.set(0,"No oversampling sweep");oversampling.addItemList(secondChoices,1);
            oversampling.setSelectedItemIndex(0,dontSendNotification);
            rates.setTextToShowWhenEmpty("Base rate below",muted);
            rates.setTooltip("Select any of 44100, 48000, 88200, 96000, 176400, 192000 Hz; separate by commas. Blank uses the base rate below.");
            oversamplingValues.setTextToShowWhenEmpty("Enter exact mode values",muted);
            reference.setTextToShowWhenEmpty("Optional: e.g. 48000,0",muted);
            engine.setText(engineSettings.joinIntoString(","),false);
            engine.setTooltip("Base host rate, block size, FFT size, default input dBFS, tone frequency. Explicit sample-rate list overrides base rate.");
            extendedBandwidth.setTooltip("Extends frequency sweep, distortion map and spectrogram ranges to up to 40 kHz; aliasing uses a higher carrier. Does not infer an internal oversampling factor.");
            addAndMakeVisible(extendedBandwidth);
            parameter.setSelectedItemIndex(0,dontSendNotification);
            parameter2.setSelectedItemIndex(0,dontSendNotification);
            values.setText("0,0.5,1",false);values2.setText("0,0.5,1",false);
            levels.setText(inputLevel,false);training.setText("sweep,multitone",false);seconds.setText("2",false);
            const StringArray titles{"Parameter","First control values","Second control","Second control values","Input levels (dBFS, up to 4)","Signals: sweep, multitone, white, sine, impulse","Active duration (0.25-10 s)","Sample rates (Hz, comma-separated)","Oversampling control","Oversampling values (native / normalized)","Reference rate, mode (transient history only)","Base rate, block, FFT, dBFS, tone Hz"};
            auto fields=controls();
            for(int i=0;i<12;++i){
                labels[static_cast<std::size_t>(i)].setText(titles[i],dontSendNotification);
                labels[static_cast<std::size_t>(i)].setFont(Font(FontOptions(13.0f)));
                addAndMakeVisible(labels[static_cast<std::size_t>(i)]);
                addAndMakeVisible(*fields[static_cast<std::size_t>(i)]);
            }
            summary.setFont(Font(FontOptions(13.0f)));summary.setJustificationType(Justification::centredLeft);
            summary.setInterceptsMouseClicks(false,false);addAndMakeVisible(summary);
        }
        std::array<Component*,12> controls(){return {&parameter,&values,&parameter2,&values2,&levels,&training,&seconds,&rates,&oversampling,&oversamplingValues,&reference,&engine};}
        void resized()override{
            auto r=getLocalBounds().reduced(4);
            auto fields=controls();
            for(int i=0;i<12;++i){
                labels[static_cast<std::size_t>(i)].setBounds(r.removeFromTop(18));
                fields[static_cast<std::size_t>(i)]->setBounds(r.removeFromTop(25).reduced(2,0));
            }
            extendedBandwidth.setBounds(r.removeFromTop(26));
            summary.setBounds(r.reduced(2));
        }
    };
    DeepDialogPlan readDeepDialogPlan(DeepParameterPanel& panel,const StringArray& ids)const{
        DeepDialogPlan result;
        auto engineValues=opa::deepTokens(panel.engine.getText().toStdString(),5);
        if(engineValues.size()!=5)throw std::invalid_argument("Base settings require rate, block, FFT, dBFS, tone Hz");
        for(auto& v:engineValues)result.engine.add(String::fromUTF8(v.c_str()));
        int first=panel.parameter.getSelectedItemIndex();
        int second=panel.parameter2.getSelectedItemIndex();
        if(first<0||first>=ids.size()||second<0||second>=ids.size())throw std::invalid_argument("Choose a valid parameter");
        result.id=ids[first];
        result.values=result.id=="-"?String("-"):panel.values.getText().trim();
        if(second>0&&(result.id=="-"||ids[second]==result.id))throw std::invalid_argument("Choose two different controls, or disable the second control");
        if(second>0){result.options.add("--axis");result.options.add(ids[second]);result.options.add(panel.values2.getText().trim());}
        result.options.add("--levels");result.options.add(panel.levels.getText().trim());
        result.options.add("--training");result.options.add(panel.training.getText().trim());
        result.options.add("--seconds");result.options.add(panel.seconds.getText().trim());

        auto rateList=panel.rates.getText().trim();
        if(rateList.isNotEmpty()){result.options.add("--sample-rates");result.options.add(rateList);}
        const int os=panel.oversampling.getSelectedItemIndex();
        if(os<0||os>=ids.size())throw std::invalid_argument("Choose a valid oversampling control");
        if(os>0){
            if(os==first||os==second)throw std::invalid_argument("Oversampling control must differ from other controls");
            auto values=panel.oversamplingValues.getText().trim();
            if(!clap())for(auto v:opa::deepValues(values.toStdString(),16))if(v<0||v>1)throw std::invalid_argument("VST3 mode values must be normalized 0-1");
            result.options.add("--oversampling-axis");result.options.add(ids[os]);result.options.add(values);
        }
        auto ref=panel.reference.getText().trim();
        if(ref.isNotEmpty()){
            auto tokens=opa::deepTokens(ref.toStdString(),2);
            if(tokens.size()!=2)throw std::invalid_argument("Reference needs rate,mode");
            result.options.add("--reference-transients");for(auto& t:tokens)result.options.add(String::fromUTF8(t.c_str()));
        }
        if(panel.extendedBandwidth.getToggleState())result.options.add("--extended-bandwidth");
        return result;
    }
    DeepDialogPlan validateDeepTests(DeepDialogPlan request,const String& csv,const String& density,bool repeatFixed,const StringArray& dynamics,bool tryLightReset=false)const{
        request.options.add("--tests");request.options.add(csv);request.options.add("--density");request.options.add(density);if(repeatFixed)request.options.add("--repeat-fixed");request.options.addArray(dynamics);if(tryLightReset)request.options.add("--try-light-reset");
        auto args=request.engine;args.add("OPA-preview");args.add(request.id);args.add(request.values);args.addArray(request.options);
        std::vector<std::string> raw;for(auto& a:args)raw.push_back(a.toStdString());
        request.parsed=opa::parseDeepMatrix(raw);request.timeoutMinutes=360;return request;
    }
    void runDeepWorker(File folder,String worker,StringArray command,int timeoutMinutes,int expectedPoints,int expectedUnits,int rawPerPoint,int testsPerPoint,bool resuming){
        auto safe=Component::SafePointer<MainView>(this);
        const auto timeoutMs=timeoutMinutes*60000;
        this->launch("Deep Capture running - "+String(timeoutMinutes/60)+" hour safety limit; Cancel to stop",supervised(worker,command,timeoutMs),timeoutMs+10000,[safe,folder,timeoutMinutes,expectedPoints](Result measured){
            if(auto* v=safe.getComponent()){
                bool ok=measured.code==0&&field(measured.output,"deep_end")=="1"&&folder.getChildFile("COMPLETE").existsAsFile();
                v->log.setText(measured.output.substring(0,16384),false);
                auto lines=StringArray::fromLines(measured.output.trim());
                lines.removeEmptyStrings();
                auto reason="Worker exit "+String(measured.code)+(lines.isEmpty()?String{}:": "+lines[lines.size()-1].trim().substring(0,150));
                int completed=0;
                for(auto& line:lines)if(line.startsWith("deep_point=")){
                    auto n=line.substring(11).trim();
                    if(n.isNotEmpty()&&n.containsOnly("0123456789"))completed=std::max(completed,std::clamp(n.getIntValue(),0,expectedPoints));
                }
                if(measured.code==124)reason="timed out after "+String(timeoutMinutes)+" min; "+String(completed)+"/"+String(expectedPoints)+" settings finished; incomplete dataset";
                else if(measured.code==-1||measured.code==125)reason="could not launch or monitor worker; see Logs";
                else if(measured.code==126)reason="worker exited abnormally; see Logs";
                else if(measured.code==0&&!ok)reason="incomplete dataset (missing completion confirmation)";
                v->status.setText(ok?"Deep Capture complete: "+field(measured.output,"deep_points")+" settings; "+field(measured.output,"deep_analysis_completed")+" analyses, "+field(measured.output,"deep_analysis_unavailable")+" unavailable":"Deep Capture failed: "+reason,dontSendNotification);
                v->uiTrace("DEEP DIALOG","worker finished | "+v->uiInputState());
                if(!v->workflowTest&&folder.isDirectory())folder.revealToUser();
            }
        });
        if(this->busy){
            this->deepWorkerDeadlineMinutes=timeoutMinutes;
            this->deepProgressFolder=folder;this->deepExpectedPoints=expectedPoints;this->deepExpectedUnits=expectedUnits;
            this->deepRawPerPoint=rawPerPoint;this->deepTestsPerPoint=testsPerPoint;
            this->deepReusedPoints=0;this->deepResumeElapsed=0;this->deepAwaitingRestore=resuming;
            this->deepProgressState={};this->deepLastPointElapsed=0;this->deepProgressFraction=0;
            this->deepProgressLabel.setText("Preparing worker - estimating time",dontSendNotification);
            this->showDeepProgress(true);this->startTimer(100);
        }
    }
    void startDeepResume(){
        if(busy||hardwareMode()||sessionRunning||chainTarget()||types.getSelectedId()<=0)return;
        auto safe=Component::SafePointer<MainView>(this);auto key=pluginKey();
        resumeChooser=std::make_unique<FileChooser>("Select resume-request.txt in an incomplete Deep Capture",File::getSpecialLocation(File::userDocumentsDirectory),"resume-request.txt");
        resumeChooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[safe,key](const FileChooser& fc){
            auto* v=safe.getComponent();if(!v||v->busy||v->pluginKey()!=key||v->hardwareMode()||v->chainTarget()||v->sessionRunning)return;
            auto selected=fc.getResult();if(selected==File{})return;
            try{
                if(selected.getFileName()!="resume-request.txt")throw std::runtime_error("Select the dataset's resume-request.txt");
                auto source=selected.getParentDirectory();auto folder=source.getSiblingFile(source.getFileName()+"-resumed");
                folder=folder.getParentDirectory().getNonexistentChildFile(folder.getFileName(),"",false);
                auto raw=opa::deepResumeArguments(std::filesystem::u8path(source.getFullPathName().toStdString()),std::filesystem::u8path(folder.getFullPathName().toStdString()));
                auto parsed=opa::parseDeepMatrix(raw);
                StringArray command{v->clap()?"--deep-clap":"--deep-vst3",v->currentPath,String(v->types.getSelectedId()-1)};
                for(auto& a:raw)command.add(String::fromUTF8(a.c_str()));
                auto cacheRoot=(v->workflowTest?v->stateDirectory:File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("OpenPluginAnalyzer")).getChildFile("stimulus-library-v1");
                command.add("--stimulus-cache");command.add(cacheRoot.getFullPathName());
                // Resuming is explicit: no source files are ever modified; the worker
                // verifies the stored plan, target identity and every reused setting.
                const auto& first=parsed.children.front();
                v->runDeepWorker(folder,v->tool(),command,360,parsed.points(),parsed.units(),static_cast<int>(first.levels.size()*(first.training.size()+1)),parsed.matrix?0:static_cast<int>(first.testsPerPoint()),!parsed.matrix);
            }catch(const std::exception& e){v->status.setText("Resume failed: "+String::fromUTF8(e.what()),dontSendNotification);}
        });
    }
    void launchDeepPlan(DeepDialogPlan request,const String& key){
        auto safe=Component::SafePointer<MainView>(this);
                auto id=request.id,values=request.values;auto plan=request.options;
                const auto timeoutMinutes=request.timeoutMinutes,expectedPoints=request.parsed.points(),expectedUnits=request.parsed.units();
                const auto& first=request.parsed.children.front();
                const int rawPerPoint=static_cast<int>(first.levels.size()*(first.training.size()+1));
                const int testsPerPoint=request.parsed.matrix?0:static_cast<int>(first.testsPerPoint());
                StringArray command{this->clap()?"--deep-clap":"--deep-vst3",this->currentPath,String(this->types.getSelectedId()-1)};
                command.addArray(request.engine);auto worker=this->tool();StringArray state;this->appendPluginSettings(state);
                this->chooseDeepDatasetFolder("Choose parent folder for new dataset",[safe,key,command,worker,state,id,values,plan,timeoutMinutes,expectedPoints,expectedUnits,rawPerPoint,testsPerPoint](File parent)mutable{
                    auto* view=safe.getComponent();if(!view||view->busy||view->pluginKey()!=key||view->hardwareMode()||view->sessionRunning||view->chainTarget()||!parent.isDirectory())return;
                    auto folder=parent.getNonexistentChildFile("OPA-deep-capture","",false);
                    command.add(folder.getFullPathName());command.add(id);command.add(values);command.addArray(plan);command.addArray(state);
                    auto cacheRoot=(view->workflowTest?view->stateDirectory:File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("OpenPluginAnalyzer")).getChildFile("stimulus-library-v1");
                    command.add("--stimulus-cache");command.add(cacheRoot.getFullPathName());
                    view->runDeepWorker(folder,worker,command,timeoutMinutes,expectedPoints,expectedUnits,rawPerPoint,testsPerPoint,false);
                });
    }
    struct DeepTestPanel final:Component{
        ComboBox presets,density,saveScope;
        ToggleButton repeatFixed{"Repeat fixed-range tests at every level"},lightReset{"Try faster VST3 resets (experimental)"};
        TextEditor name;
        TextButton save{"Save preset"},clear{"Clear all"},all{"Select all"},dynamicConfig{"Dynamics settings..."};
        String staticConfig="-60,0,1,0.5,3,0.02,adaptive",stepConfig="-36,-6,0.5,1,3,0.1",rampConfig="-60,0,0.25,1,1";
        Label message;
        std::vector<std::unique_ptr<ToggleButton>> boxes;
        StringArray ids,lists;
        std::vector<bool> fullFlags;
        File directory;
        std::function<void()> changed;
        std::function<String()> snapshotFull;
        std::function<void(const String&)> restoreFull;
        DeepTestPanel(File dir,bool vst3):directory(std::move(dir)){
            const StringArray titles{"Frequency / phase","Harmonic distortion","Stereo transfer","IMD (two-tone)","Hammerstein kernels","Attack / release","Silent noise","Mono impulse / decay","Broadband transfer","Stereo broadband","Aliasing","Waveform scope","Level sweep","Frequency sweep","Distortion map","IMD vs level","IMD vs frequency","IMD frequency / level map","IMD pair map","Transient dynamics ramp","Driven noise","Noise vs level","Spectrogram","Stereo impulse / decay","Static compression curve","Transient bursts / history"};
            for(auto& id:opa::deepAnalysisIds())ids.add(String::fromUTF8(id.c_str()));
            for(int i=0;i<ids.size();++i){
                auto box=std::make_unique<ToggleButton>(titles[i]);box->onClick=[this]{if(changed)changed();};
                addAndMakeVisible(*box);boxes.push_back(std::move(box));
            }
            for(auto* c:std::initializer_list<Component*>{&presets,&density,&repeatFixed,&name,&save,&clear,&all,&message,&dynamicConfig,&saveScope})addAndMakeVisible(c);
            if(vst3)addAndMakeVisible(lightReset);
            lightReset.setTooltip("Opt-in: compare light stop/start with full reset for each setting; fall back on mismatch. Finite check, not a universal guarantee.");
            lightReset.onClick=[this]{if(changed)changed();};
            density.addItem("Compact grids",1);density.addItem("Standard grids",2);density.addItem("Fine grids",3);density.addItem("Adaptive frequency sweep",4);
            density.setSelectedId(2,dontSendNotification);density.onChange=[this]{if(changed)changed();};
            repeatFixed.onClick=[this]{if(changed)changed();};
            name.setTextToShowWhenEmpty("User preset name",muted);
            saveScope.addItem("Tests only",1);saveScope.addItem("Full setup",2);saveScope.setSelectedId(1,dontSendNotification);
            saveScope.setTooltip("Tests only saves checkbox selections. Full setup saves every Deep Capture setting except the output folder.");
            message.setColour(Label::textColourId,accent);
            auto add=[&](String title,String csv,bool full=false){lists.add(csv);fullFlags.push_back(full);presets.addItem(title,lists.size());};
            add("Raw audio only","-");
            add("EQ","linear,stereo,level-sweep");
            add("Dynamics","linear,harmonic,stereo,dynamics-step,static-compression,transient-history");
            add("Saturation / distortion","linear,harmonic,stereo,imd,level-sweep,frequency-sweep,aliasing");
            add("Hybrid behavioural","linear,harmonic,stereo,imd,dynamics-step,level-sweep,static-compression,aliasing,transient-history");
            add("Reverb","linear,stereo,reverb,reverb-stereo");
            add("Comprehensive diagnostics",ids.joinIntoString(","));
            add("Drum Toaster 2","linear,harmonic,stereo,imd,dynamics-step,level-sweep,frequency-sweep,static-compression,aliasing,transient-history");
            add("Drum Toaster 2 - transient supplement","transient-history");
            if(directory.isDirectory())for(auto& file:directory.findChildFiles(File::findFiles,false,"*.opa-tests")){
                auto csv=file.loadFileAsString().trim();
                if(valid(csv))add("User: "+file.getFileNameWithoutExtension(),csv);
            }
            if(directory.isDirectory())for(auto& file:directory.findChildFiles(File::findFiles,false,"*.opa-setup")){
                if(file.getSize()>65536)continue;
                auto xml=file.loadFileAsString();
                if(auto doc=parseXML(xml);doc&&doc->hasTagName("opa-deep-setup")&&doc->getIntAttribute("version")==1)
                    add("User setup: "+file.getFileNameWithoutExtension(),xml,true);
            }
            presets.onChange=[this]{
                auto i=presets.getSelectedItemIndex();if(i<0)return;
                try{
                    if(fullFlags[static_cast<std::size_t>(i)]){
                        if(!restoreFull)throw std::runtime_error("Full setup unavailable");
                        restoreFull(lists[i]);saveScope.setSelectedId(2,dontSendNotification);
                    }else{apply(lists[i]);saveScope.setSelectedId(1,dontSendNotification);}
                    message.setText("Loaded: "+presets.getItemText(i),dontSendNotification);
                    if(changed)changed();
                }catch(const std::exception& e){message.setText(String::fromUTF8(e.what()),dontSendNotification);}
            };
            presets.setSelectedId(5,dontSendNotification);apply(lists[4]);
            clear.onClick=[this]{apply("-");if(changed)changed();};
            all.onClick=[this]{apply(ids.joinIntoString(","));if(changed)changed();};
            save.onClick=[this]{
                auto n=name.getText().trim();
                if(n.isEmpty()||n.length()>64||!n.containsOnly("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-")){
                    message.setText("Use a preset name with letters, numbers, spaces, _ or -",dontSendNotification);return;}
                const bool full=saveScope.getSelectedId()==2;
                String contents;
                try{if(full){if(!snapshotFull)throw std::runtime_error("Full setup unavailable");contents=snapshotFull();}else contents=csv()+"\n";}
                catch(const std::exception& e){message.setText(String::fromUTF8(e.what()),dontSendNotification);return;}
                if(directory.createDirectory().failed()||!directory.getChildFile(n+(full?".opa-setup":".opa-tests")).replaceWithText(contents)){
                    message.setText("Could not save preset",dontSendNotification);return;}
                auto label=(full?String("User setup: "):String("User: "))+n;
                int found=-1;for(int i=0;i<presets.getNumItems();++i)if(presets.getItemText(i)==label){found=i;break;}
                if(found<0){lists.add(contents);fullFlags.push_back(full);presets.addItem(label,lists.size());found=lists.size()-1;}else lists.set(found,contents);
                presets.setSelectedItemIndex(found,dontSendNotification);
                message.setText("Saved: "+n,dontSendNotification);
            };
            dynamicConfig.onClick=[this]{openDynamicsSettings();};
            dynamicConfig.setTooltip("Configure static level grid, dwell and settling, and step/ramp observation durations. Full setup presets retain these values.");
            setSize(620,464);
        }
        StringArray dynamicsArgs()const{
            StringArray args;auto selected=StringArray::fromTokens(csv(),",","");
            auto append=[&](const String& id,const String& flag,const String& values,const String& defaults){
                // Untouched defaults need no explicit flag. Preserve every edited
                // token so an empty/malformed value cannot disappear silently.
                if(!selected.contains(id)||values==defaults)return;
                args.add(flag);auto tokens=StringArray::fromTokens(values,",","");
                const auto expected=flag=="--static-observation"?7:flag=="--step-observation"?6:5;
                if(tokens.size()!=expected||values.startsWith(",")||values.endsWith(",")){args.add("invalid-observation-list");return;}
                for(auto& token:tokens)args.add(token.trim());
            };
            append("static-compression","--static-observation",staticConfig,"-60,0,1,0.5,3,0.02,adaptive");
            append("dynamics-step","--step-observation",stepConfig,"-36,-6,0.5,1,3,0.1");
            append("dynamics-ramp","--ramp-observation",rampConfig,"-60,0,0.25,1,1");
            return args;
        }
        void openDynamicsSettings(){
            auto safe=Component::SafePointer<DeepTestPanel>(this);
            auto* dialog=new AlertWindow("Dynamics observation","Enter comma-separated values in the order shown. Levels in dBFS, times in seconds, tolerances in dB. Static adaptive stops at stability; fixed observes the full dwell. Only selected tests use these settings.",MessageBoxIconType::NoIcon,this);
            dialog->addTextEditor("static",staticConfig,"Static: low, high, step (dB), min, max, tolerance, adaptive/fixed");
            dialog->addTextEditor("step",stepConfig,"Step: low, high, baseline, high hold, release, tolerance");
            dialog->addTextEditor("ramp",rampConfig,"Ramp: low, high, baseline, up time, down time");
            dialog->addButton("Apply",1,KeyPress(KeyPress::returnKey));dialog->addButton("Defaults",2);dialog->addButton("Cancel",0,KeyPress(KeyPress::escapeKey));
            dialog->enterModalState(true,ModalCallbackFunction::create([safe,dialog](int result){
                auto* panel=safe.getComponent();if(!panel||result==0)return;
                if(result==2){panel->staticConfig="-60,0,1,0.5,3,0.02,adaptive";panel->stepConfig="-36,-6,0.5,1,3,0.1";panel->rampConfig="-60,0,0.25,1,1";}
                else{panel->staticConfig=dialog->getTextEditorContents("static").trim();panel->stepConfig=dialog->getTextEditorContents("step").trim();panel->rampConfig=dialog->getTextEditorContents("ramp").trim();}
                panel->dynamicConfig.setButtonText(panel->dynamicsArgs().isEmpty()?"Dynamics settings...":"Dynamics settings (custom)");
                if(panel->changed)panel->changed();
            }),true);
        }
        bool valid(const String& list)const{
            if(list=="-")return true;
            auto tokens=StringArray::fromTokens(list,",","");
            StringArray seen;
            for(auto& t:tokens){if(!ids.contains(t)||seen.contains(t))return false;seen.add(t);}
            return !tokens.isEmpty();
        }
        String densityId()const{const StringArray ids{"compact","standard","fine","adaptive"};return ids[std::clamp(density.getSelectedId()-1,0,3)];}
        String csv()const{
            StringArray selected;
            for(int i=0;i<ids.size();++i)if(boxes[static_cast<std::size_t>(i)]->getToggleState())selected.add(ids[i]);
            return selected.isEmpty()?String("-"):selected.joinIntoString(",");
        }
        void apply(const String& list){
            auto tokens=StringArray::fromTokens(list,",","");
            for(int i=0;i<ids.size();++i)boxes[static_cast<std::size_t>(i)]->setToggleState(tokens.contains(ids[i]),dontSendNotification);
        }
        void resized()override{
            auto r=getLocalBounds().reduced(3);
            auto top=r.removeFromTop(32);all.setBounds(top.removeFromRight(88).reduced(2));clear.setBounds(top.removeFromRight(88).reduced(2));presets.setBounds(top.reduced(2));
            auto edit=r.removeFromTop(32);save.setBounds(edit.removeFromRight(110).reduced(2));saveScope.setBounds(edit.removeFromRight(132).reduced(2));name.setBounds(edit.reduced(2));
            auto resolution=r.removeFromTop(32);density.setBounds(resolution.removeFromLeft(215).reduced(2));repeatFixed.setBounds(resolution.reduced(2));
            auto dynamicsRow=r.removeFromTop(32);if(lightReset.isVisible())lightReset.setBounds(dynamicsRow.removeFromRight(310).reduced(2));dynamicConfig.setBounds(dynamicsRow.reduced(2));
            message.setBounds(r.removeFromBottom(24));
            for(int i=0;i<13;++i){auto row=r.removeFromTop(23);boxes[static_cast<std::size_t>(i)]->setBounds(row.removeFromLeft(row.getWidth()/2));if(i+13<ids.size())boxes[static_cast<std::size_t>(i+13)]->setBounds(row);}
        }
    };
    struct DeepSetupPanel final:Component{
        DeepParameterPanel parameters;
        DeepTestPanel tests;
        StringArray controlIds,controlLabels;
        String target;
        DeepSetupPanel(const StringArray& labels,const String& inputLevel,File directory,bool vst3,
                       StringArray ids={"-"},String key={},StringArray engineSettings={"48000","512","65536","-18","1000"})
            :parameters(labels,inputLevel,engineSettings),tests(std::move(directory),vst3),controlIds(std::move(ids)),controlLabels(labels),target(std::move(key)){
            addAndMakeVisible(parameters);addAndMakeVisible(tests);setSize(1040,655);
            tests.snapshotFull=[this]{return fullSetup();};
            tests.restoreFull=[this](const String& xml){loadFullSetup(xml);};
        }
        String targetToken()const{return Base64::toBase64(target.toRawUTF8(),target.getNumBytesAsUTF8());}
        String stableName(int i)const{return i==0?String("-"):controlLabels[i].upToFirstOccurrenceOf(" [",false,false);}
        String fullSetup()const{
            XmlElement xml("opa-deep-setup");xml.setAttribute("version",1);xml.setAttribute("target",targetToken());
            auto storeAxis=[&](const String& prefix,const ComboBox& box){
                int i=box.getSelectedItemIndex();if(i<0||i>=controlIds.size())throw std::runtime_error("Invalid preset control");
                xml.setAttribute(prefix+"_id",controlIds[i]);xml.setAttribute(prefix+"_name",stableName(i));
            };
            storeAxis("primary",parameters.parameter);storeAxis("secondary",parameters.parameter2);storeAxis("oversampling",parameters.oversampling);
            xml.setAttribute("values",parameters.values.getText());xml.setAttribute("values2",parameters.values2.getText());
            xml.setAttribute("levels",parameters.levels.getText());xml.setAttribute("signals",parameters.training.getText());xml.setAttribute("seconds",parameters.seconds.getText());
            xml.setAttribute("rates",parameters.rates.getText());xml.setAttribute("mode_values",parameters.oversamplingValues.getText());xml.setAttribute("reference",parameters.reference.getText());xml.setAttribute("engine",parameters.engine.getText());
            xml.setAttribute("bandwidth",parameters.extendedBandwidth.getToggleState()?1:0);
            xml.setAttribute("tests",tests.csv());xml.setAttribute("density",tests.density.getSelectedId());xml.setAttribute("repeat_fixed",tests.repeatFixed.getToggleState()?1:0);
            xml.setAttribute("light_reset",tests.lightReset.getToggleState()?1:0);
            xml.setAttribute("static",tests.staticConfig);xml.setAttribute("step",tests.stepConfig);xml.setAttribute("ramp",tests.rampConfig);
            return xml.toString();
        }
        void loadFullSetup(const String& saved){
            auto xml=parseXML(saved);
            if(!xml||!xml->hasTagName("opa-deep-setup")||xml->getIntAttribute("version")!=1||xml->getStringAttribute("target")!=targetToken())
                throw std::runtime_error("Full setup belongs to a different plugin or format");
            auto axis=[&](const String& prefix){
                auto i=controlIds.indexOf(xml->getStringAttribute(prefix+"_id"));
                if(i<0||stableName(i)!=xml->getStringAttribute(prefix+"_name"))throw std::runtime_error("Saved parameter is unavailable or renamed");
                return i;
            };
            int first=axis("primary"),second=axis("secondary"),os=axis("oversampling");
            auto csv=xml->getStringAttribute("tests");int density=xml->getIntAttribute("density");
            if(!tests.valid(csv)||density<1||density>4)throw std::runtime_error("Invalid saved tests or grid density");
            for(auto field:{"values","values2","levels","signals","seconds","rates","mode_values","reference","engine","bandwidth","repeat_fixed","light_reset","static","step","ramp"})
                if(!xml->hasAttribute(field))throw std::runtime_error("Incomplete full setup");
            parameters.parameter.setSelectedItemIndex(first,dontSendNotification);parameters.parameter2.setSelectedItemIndex(second,dontSendNotification);parameters.oversampling.setSelectedItemIndex(os,dontSendNotification);
            parameters.values.setText(xml->getStringAttribute("values"),false);parameters.values2.setText(xml->getStringAttribute("values2"),false);
            parameters.levels.setText(xml->getStringAttribute("levels"),false);parameters.training.setText(xml->getStringAttribute("signals"),false);parameters.seconds.setText(xml->getStringAttribute("seconds"),false);
            parameters.rates.setText(xml->getStringAttribute("rates"),false);parameters.oversamplingValues.setText(xml->getStringAttribute("mode_values"),false);parameters.reference.setText(xml->getStringAttribute("reference"),false);parameters.engine.setText(xml->getStringAttribute("engine"),false);
            parameters.extendedBandwidth.setToggleState(xml->getBoolAttribute("bandwidth"),dontSendNotification);
            tests.apply(csv);tests.density.setSelectedId(density,dontSendNotification);tests.repeatFixed.setToggleState(xml->getBoolAttribute("repeat_fixed"),dontSendNotification);
            tests.lightReset.setToggleState(xml->getBoolAttribute("light_reset")&&tests.lightReset.isVisible(),dontSendNotification);
            tests.staticConfig=xml->getStringAttribute("static");tests.stepConfig=xml->getStringAttribute("step");tests.rampConfig=xml->getStringAttribute("ramp");
            tests.dynamicConfig.setButtonText(tests.dynamicsArgs().isEmpty()?"Dynamics settings...":"Dynamics settings (custom)");
        }
        void resized()override{
            auto r=getLocalBounds();
            parameters.setBounds(r.removeFromLeft(408));
            r.removeFromLeft(12);tests.setBounds(r.withHeight(464));
        }
    };
    // AlertWindow caps its width at 70% of the desktop and positions custom
    // components at 10% without resizing them. A wide custom panel is clipped.
    // Use a dedicated modal with a scrollable content area and fixed footer.
    struct DeepConfigurationContent final:Component{
        std::shared_ptr<DeepSetupPanel> setup;
        Viewport viewport;
        Label guidance,statusLine;
        TextButton choose{"Choose folder"},cancel{"Cancel"};
        explicit DeepConfigurationContent(std::shared_ptr<DeepSetupPanel> p):setup(std::move(p)){
            guidance.setText("Choose controls, input signals and measurement tests. Pink noise is reserved for verification.",dontSendNotification);
            guidance.setJustificationType(Justification::centredLeft);
            guidance.setFont(Font(FontOptions(13.0f)));
            addAndMakeVisible(guidance);addAndMakeVisible(statusLine);addAndMakeVisible(viewport);
            statusLine.setJustificationType(Justification::centredLeft);statusLine.setFont(Font(FontOptions(13.0f)));addAndMakeVisible(choose);addAndMakeVisible(cancel);
            viewport.setViewedComponent(setup.get(),false);
            viewport.setScrollBarsShown(true,true);
            choose.addShortcut(KeyPress(KeyPress::returnKey));cancel.addShortcut(KeyPress(KeyPress::escapeKey));
            setSize(1080,574);
        }
        void paint(Graphics& g)override{g.fillAll(bg);}
        void resized()override{
            auto r=getLocalBounds().reduced(12);
            guidance.setBounds(r.removeFromTop(30));
            auto footer=r.removeFromBottom(42);
            statusLine.setBounds(r.removeFromBottom(42));
            auto buttons=footer.withSizeKeepingCentre(250,34);
            choose.setBounds(buttons.removeFromLeft(142));buttons.removeFromLeft(8);cancel.setBounds(buttons);
            viewport.setBounds(r.reduced(0,4));
        }
    };
    struct DeepConfigurationDialog final:DialogWindow{
        DeepConfigurationContent* content;
        DeepConfigurationDialog(Component* owner,std::shared_ptr<DeepSetupPanel> p)
            :DialogWindow("Deep Capture",bg,true),content(new DeepConfigurationContent(std::move(p))){
            setLookAndFeel(&owner->getLookAndFeel());
            setUsingNativeTitleBar(true);
            setContentOwned(content,true);
            setResizable(true,false);
            auto* display=Desktop::getInstance().getDisplays().getDisplayForRect(owner->getScreenBounds());
            auto work=display?display->userArea:juce::Rectangle<int>(0,0,1280,720);
            // Reserve room for native chrome, taskbar and a small desktop margin.
            auto w=std::min(1100,std::max(1,work.getWidth()-40));
            auto h=std::min(610,std::max(1,work.getHeight()-70));
            setResizeLimits(std::min(w,420),std::min(h,300),std::max(w,1400),std::max(h,900));
            centreAroundComponent(owner,w,h);
            setBounds(getBounds().constrainedWithin(work));
            content->choose.onClick=[this]{if(content->choose.isEnabled())exitModalState(1);};
            content->cancel.onClick=[this]{exitModalState(0);};
        }
        ~DeepConfigurationDialog()override{setLookAndFeel(nullptr);}
        void closeButtonPressed()override{exitModalState(0);}
    };
    void startDeepCapture(){
        if(busy||deepChooser||hardwareMode()||sessionRunning||chainTarget()||types.getSelectedId()<=0)return;
        auto key=pluginKey();StringArray args{clap()?"--params":"--params-vst3",currentPath,String(types.getSelectedId()-1)};
        if(!clap())args.addArray(settings());appendPluginSettings(args);
        launch("Reading capture parameters...",supervised(tool(),args,30000),35000,[this,key](Result r){
            if(r.code!=0||field(r.output,"params_end")!="1"){status.setText("Cannot discover parameters - see Logs",dontSendNotification);log.setText(r.output,false);return;}
            StringArray labels,ids;labels.add("Current saved state (no sweep)");ids.add("-");
            std::map<String,StringArray> modeValues,modeLabels;
            for(auto& line:StringArray::fromLines(r.output)){
                if(line.startsWith("param_choice=")){
                    auto cols=StringArray::fromTokens(line.substring(13),"\t","");
                    if(cols.size()>=2&&cols[0].containsOnly("0123456789")){
                        modeValues[cols[0]].add(cols[1]);modeLabels[cols[0]].add(cols[1]+": "+(cols.size()>2?cols[2]:String("(unnamed)")));
                    }
                    continue;
                }
                if(!line.startsWith("param="))continue;auto cols=StringArray::fromTokens(line.substring(6),"\t","");
                if(cols.size()!=5||!cols[0].containsOnly("0123456789"))continue;
                labels.add(cols[4]+" ["+cols[1]+" ... "+cols[2]+"] current "+cols[3]);ids.add(cols[0]);
            }
            auto dir=File::getSpecialLocation(File::userApplicationDataDirectory).getChildFile("OpenPluginAnalyzer").getChildFile("capture-presets");
            if(workflowTest)dir=stateDirectory.getChildFile("capture-presets");
            auto panel=std::make_shared<DeepSetupPanel>(labels,String(level.getSelectedId()-101),dir,!clap(),ids,key,settings());
            auto* dialog=new DeepConfigurationDialog(this,panel);
            auto safe=Component::SafePointer<MainView>(this);
            auto readPlan=[safe,ids,p=panel.get()]{
                auto* self=safe.getComponent();
                if(!self)throw std::runtime_error("Capture target unavailable");
                return self->validateDeepTests(self->readDeepDialogPlan(p->parameters,ids),
                    p->tests.csv(),p->tests.densityId(),p->tests.repeatFixed.getToggleState(),p->tests.dynamicsArgs(),p->tests.lightReset.getToggleState());
            };
            panel->tests.snapshotFull=[readPlan,p=panel.get()]{readPlan();return p->fullSetup();};
            auto refreshPlan=[readPlan,dialog,p=panel.get()]{
                auto& summary=p->parameters.summary;
                try{
                    auto plan=readPlan();
                    auto& o=plan.parsed;
                    auto staticSeconds=o.staticSeconds();
                    summary.setColour(Label::textColourId,accent);
                    summary.setText(String(static_cast<int>(o.children.size()))+" rate/mode conditions | "+String(o.points())+" settings\n"+
                        String(o.pairs())+" audio pairs (incl. verification) | "+String(o.analyses())+" analyses\n"+
                        String(static_cast<int>(o.cells()))+" grid / plateau cells (max) | "+
                        (staticSeconds>0?"Static max "+String(staticSeconds,1)+" s (not ETA)":String("Six-hour safety watchdog")),dontSendNotification);
                    dialog->content->statusLine.setColour(Label::textColourId,accent);
                    dialog->content->statusLine.setText(String(o.points())+" settings | "+String(o.analyses())+" analyses | "+String(o.children.size())+" conditions",dontSendNotification);
                    dialog->content->choose.setEnabled(true);
                }catch(const std::exception& e){
                    summary.setColour(Label::textColourId,Colour(0xffffa88b));
                    summary.setText(String::fromUTF8(e.what()),dontSendNotification);
                    dialog->content->statusLine.setColour(Label::textColourId,Colour(0xffffa88b));
                    dialog->content->statusLine.setText(String::fromUTF8(e.what()),dontSendNotification);
                    dialog->content->choose.setEnabled(false);
                }
            };
            auto& inputs=panel->parameters;
            for(auto* box:{&inputs.parameter,&inputs.parameter2})box->onChange=refreshPlan;
            inputs.oversampling.onChange=[refreshPlan,p=panel.get(),ids,modeValues,modeLabels]{
                auto& in=p->parameters;auto choice=in.oversampling.getSelectedItemIndex();
                if(choice>0&&choice<ids.size()){
                    auto it=modeValues.find(ids[choice]);auto names=modeLabels.find(ids[choice]);
                    if(it!=modeValues.end()){
                        in.oversamplingValues.setText(it->second.joinIntoString(","),false);
                        if(names!=modeLabels.end())in.oversamplingValues.setTooltip(names->second.joinIntoString("\n")+"\nEdit the list to select a subset.");
                    }else{
                        in.oversamplingValues.setText("",false);
                        in.oversamplingValues.setTooltip("No finite discrete mode list exposed. Enter exact values manually.");
                    }
                }else in.oversamplingValues.setText("",false);
                refreshPlan();
            };
            inputs.extendedBandwidth.onClick=refreshPlan;
            for(auto* edit:{&inputs.values,&inputs.values2,&inputs.levels,&inputs.training,&inputs.seconds,&inputs.rates,&inputs.oversamplingValues,&inputs.reference,&inputs.engine})edit->onTextChange=refreshPlan;
            panel->tests.changed=refreshPlan;refreshPlan();
            uiTrace("DEEP DIALOG","opening unified configuration");
            dialog->enterModalState(true,ModalCallbackFunction::create([safe,readPlan,key,panel](int result){
                auto* self=safe.getComponent();if(!self||self->busy||self->pluginKey()!=key)return;
                self->uiTrace("DEEP DIALOG","configuration result="+String(result)+" | "+self->uiInputState());
                if(result!=1){self->status.setText("Deep Capture cancelled",dontSendNotification);return;}
                try{self->launchDeepPlan(readPlan(),key);}
                catch(const std::exception& e){self->status.setText("Deep Capture plan: "+String::fromUTF8(e.what()),dontSendNotification);}
            }),true);
        });
    }
    void readParams(){
        clearParams();
        StringArray args{"--params",currentPath,String(types.getSelectedId()-1)};appendPluginSettings(args);
        launch("Reading CLAP parameters...",supervised(tool(),args,30000),35000,[this](Result r){
            if(r.code!=0||field(r.output,"params_end")!="1"){log.setText(r.output,false);status.setText("Parameter discovery failed",dontSendNotification);return;}
            for(auto& line:StringArray::fromLines(r.output)){
                if(!line.startsWith("param="))continue;
                auto cols=StringArray::fromTokens(line.substring(6),"\t","");
                if(cols.size()!=5)continue;
                Param p{cols[0],cols[4],cols[1].getDoubleValue(),cols[2].getDoubleValue(),cols[3].getDoubleValue()};
                if(!std::isfinite(p.min)||!std::isfinite(p.max)||!std::isfinite(p.value)||p.min>p.max)continue;
                parameters.push_back(p);paramChoice.addItem(p.name+" ["+String(p.min)+"..."+String(p.max)+"]",static_cast<int>(parameters.size()));
            }
            if(!parameters.empty())paramChoice.setSelectedId(1,sendNotificationSync);
            status.setText(parameters.empty()?"No editable CLAP parameters":"Choose a CLAP parameter, enter its native value, then Apply",dontSendNotification);
        });
    }
    void appendImd(StringArray& args){
        if(pairMapSelected()){args.add("imd-pair-map");args.add("0");args.add("0");args.add(imdRatio.getText().trim());args.add("4");args.add(imdStart.getText().trim());args.add(imdStop.getText().trim());args.add(String(imdResolution.getSelectedId()));args.add("10");args.add("5");return;}
        args.add(imdRun.getSelectedId()==2?"imd-sweep":imdRun.getSelectedId()==3?"imd-frequency-sweep":imdRun.getSelectedId()==4?"imd-map":"imd");
        int strategy=imdRun.getSelectedId()>=3?imdStrategy.getSelectedId()-1:0;
        args.add(strategy==3||strategy==4?"0":imdLow.getText().trim());
        args.add(strategy==2||strategy==4?"0":imdHigh.getText().trim());
        args.add(imdRatio.getText().trim());
        if(imdRun.getSelectedId()!=1){
            args.add(String(strategy));args.add(strategy==0?"20":imdStart.getText().trim());args.add(strategy==0?"20000":imdStop.getText().trim());
            args.add(String(imdResolution.getSelectedId()));args.add(strategy==4?imdSpacing.getText().trim():String("10"));args.add(String(imdStep.getSelectedId()));
        }
    }
    bool autoRefreshMayRun(){
#if JUCE_WINDOWS
        auto* top=getTopLevelComponent();auto hwnd=top?static_cast<HWND>(top->getWindowHandle()):nullptr;
        if(!hwnd||IsIconic(hwnd))return false;
        auto owns=[hwnd](HWND h){return h&&(h==hwnd||IsChild(hwnd,h));};
        POINT cursor{};if(owns(GetForegroundWindow())||(GetCursorPos(&cursor)&&owns(WindowFromPoint(cursor))))return false;
#else
        if(isMouseOver(true)||hasKeyboardFocus(true))return false;
#endif
        return true;
    }
    void requestSession(){
        if(analysis.getSelectedId()==8||stageEditing)return;
        if(!sessionRunning||sessionPending||sessionClosing||!sessionDir.getChildFile("ready").existsAsFile())return;
        StringArray args=settings();
        auto mode=analysis.getSelectedId();
        if(mode==2&&linearMethod.getSelectedId()==1)args.add("steady");
        if(mode==2&&linearMethod.getSelectedId()==3)args.add("broadband");
        if(mode==1&&extendedScope())appendScope(args);
        if(mode==3)appendSweep(args);
        if(mode==5)args.add("aliasing");
        if(mode==6)args.add("hammerstein");
        if(mode==7)args.add("performance");
        if(mode==10)args.add(stereoMethod.getSelectedId()==1?"stereo-broadband":"stereo");
        if(mode==11)appendNoise(args);
        if(mode==12)appendReverb(args);
        if(mode==9){appendImd(args);imdProgressSeen=imdRendered=0;imdLastPaint=softCancelAt=0;imdProgressData.clear();sessionDir.getChildFile("stop-measurement").deleteFile();imdLastProgress=Time::getMillisecondCounterHiRes();
            for(int i=1;i<=1000;++i)sessionDir.getChildFile("imd-progress-"+String(i)).deleteFile();
            clearResult();
        }
        if(mode==4)appendDynamics(args);
        auto request=sessionDir.getChildFile("request");
        auto message=String(mode==2?"linear":"tone")+" "+args.joinIntoString(" ")+"\n";
        try{
            if(request.existsAsFile()||sessionDir.getChildFile("response").existsAsFile())
                throw std::runtime_error("Previous editor message not yet consumed");
            opa::publish(std::filesystem::u8path(request.getFullPathName().toStdString()),message.toStdString());
        }catch(const std::exception& e){
            status.setText("Cannot write editor request - see Logs",dontSendNotification);
            diagnostic("MAILBOX WRITE ERROR",String(e.what()));autoRefresh.setToggleState(false,dontSendNotification);return;
        }
        diagnostic("MEASURE REQUEST",currentPath+" | type="+types.getText()+" | "+analysis.getText()+" | "+args.joinIntoString(" "));
        captureMetadata(false);if(liveChain){measurementMeta["type"]=liveChainIndex==0?"Live Chain A":"Live Chain B";measurementMeta["format"]="VST3 serial chain";String description;for(auto& stage:chains[liveChainIndex]){if(description.isNotEmpty())description+=" > ";description+=stageLabel(stage);}measurementMeta["plugin"]=description.toStdString();measurementMeta["state_source"]="Live chain editor settings";}sessionMode=mode;sessionPending=true;lastRequest=Time::getMillisecondCounterHiRes();
        setBusy(true);status.setText(liveChain?"Measuring live chain...":"Measuring the open plugin...",dontSendNotification);
    }
    void pollOfflineImd(bool finishing=false){
        if(offlineImdDir==File{})return;
        auto now=Time::getMillisecondCounterHiRes();
        auto final=offlineImdDir.getChildFile("imd-final");
        if(final.existsAsFile()){
            if(offlineImdFinalAt==0){
                offlineImdSnapshot=final.loadFileAsString();offlineImdFinalAt=now;
                diagnostic("IMD DATA READY","Closed editor | completed="+field(offlineImdSnapshot,"imd_sweep_completed")+" / "+field(offlineImdSnapshot,"imd_sweep_points"));
                if(!finishing){
                    handleImd(Result{field(offlineImdSnapshot,"imd_error").isNotEmpty()?1:0,offlineImdSnapshot});
                    status.setText("Measurement data ready - releasing plugin worker...",dontSendNotification);
                }
            }
            if(!finishing&&!cancelRequested&&now-offlineImdFinalAt>10000){cancelActive("Plugin cleanup timed out");return;}
            return;
        }
        File latest;
        for(int i=offlineImdSeen+1;i<=1000;++i){
            auto f=offlineImdDir.getChildFile("imd-progress-"+String(i));
            if(!f.existsAsFile())break;
            latest=f;offlineImdSeen=i;
        }
        if(latest!=File{}){
            offlineImdProgressAt=now;offlineImdSnapshot=latest.loadFileAsString();
            if(!finishing&&!cancelRequested&&softCancelAt==0&&now-imdLastPaint>=250){
                imdLastPaint=now;handleImd(Result{0,offlineImdSnapshot});imdRendered=offlineImdSeen;
            }
        }
        if(finishing||cancelRequested)return;
        if(softCancelAt>0){if(now-softCancelAt>4000){softCancelAt=0;cancelActive("Measurement stop timed out");}return;}
        if(offlineImdSeen>=0&&imdRendered!=offlineImdSeen&&now-imdLastPaint>=250){
            imdLastPaint=now;imdRendered=offlineImdSeen;handleImd(Result{0,offlineImdSnapshot});
        }
        if(now-offlineImdProgressAt>30000){cancelActive("No IMD measurement progress");return;}
        if(offlineImdSeen<0)status.setText("Preparing plugin for IMD sweep ("+String((now-workerStartedAt)/1000.,1)+" s)",dontSendNotification);
    }
    void finishOfflineImd(Result r,bool cancelled,const String& reason){
        stopTimer();pollOfflineImd(true);
        auto data=offlineImdSnapshot;auto dir=offlineImdDir;
        offlineImdDir=File{};offlineImdSnapshot.clear();offlineImdFinalAt=0;dir.deleteRecursively();
        bool complete=field(data,"imd_end")=="1";
        if(complete){
            handleImd(Result{0,data});
            if(r.code!=0||cancelled)status.setText("IMD complete - plugin cleanup interrupted; data retained",dontSendNotification);
        }else if(field(data,"imd_cancelled")=="1"||field(data,"imd_sweep_completed").getIntValue()>0){
            if(cancelled&&field(data,"imd_cancelled")!="1")data+="imd_cancelled=1\n";
            else if(r.code!=0&&field(data,"imd_error").isEmpty())data+="imd_error=Worker exited before sweep completion\n";
            handleImd(Result{field(data,"imd_error").isNotEmpty()?1:0,data});
        }else if(cancelled){clearResult();status.setText(reason+" - no completed cells",dontSendNotification);}
        else handleImd(std::move(r));
        setBusy(false);
        diagnostic("IMD IDLE","Closed editor | measure="+String(measure.isEnabled()?1:0)+" tabs="+String(linearTab.isEnabled()?1:0)+" export="+String(exportCsv.isEnabled()?1:0)+" | "+status.getText());
    }
    void timerCallback()override{
        if(!sessionRunning){
            if(busy&&!cancelRequested&&deepWorkerDeadlineMinutes>0){
                auto elapsed=std::max(0,static_cast<int>((Time::getMillisecondCounterHiRes()-workerStartedAt)/1000.));
                if(elapsed!=deepElapsedSeconds){
                    deepElapsedSeconds=elapsed;
                    auto snapshot=opa::deepReadProgress(std::filesystem::u8path(deepProgressFolder.getFullPathName().toStdString()),deepExpectedPoints,deepExpectedUnits,deepProgressState);
                    if(deepAwaitingRestore){
                        auto count=deepProgressFolder.getChildFile("resume-count.txt");
                        if(count.existsAsFile()){auto raw=count.loadFileAsString().trim();if(raw.isNotEmpty()&&raw.containsOnly("0123456789")){
                            deepReusedPoints=std::clamp(raw.getIntValue(),0,deepExpectedPoints);deepResumeElapsed=elapsed;deepAwaitingRestore=false;
                        }}
                    }
                    if(snapshot.points>deepProgressState.points&&snapshot.points>deepReusedPoints)deepLastPointElapsed=elapsed;
                    deepProgressState=std::move(snapshot);
                    const double partialTest=deepProgressState.cellTotal>0?double(deepProgressState.cellDone)/deepProgressState.cellTotal:0.;
                    deepProgressFraction=deepProgressState.units==deepExpectedUnits?1.0:std::min(0.99,(deepProgressState.units+partialTest)/std::max(1,deepExpectedUnits));
                    auto remaining=deepAwaitingRestore?std::optional<int>{}:opa::deepRemainingSeconds(deepExpectedPoints-deepReusedPoints,std::max(0,deepProgressState.points-deepReusedPoints),elapsed-deepResumeElapsed,std::max(0,deepLastPointElapsed-deepResumeElapsed));
                    auto duration=[](int seconds){return String(seconds/60)+"m "+String(seconds%60)+"s";};
                    String eta=deepAwaitingRestore?String("Verifying checkpoints"):remaining?(*remaining==0?String("Finalising"):String("~")+duration(*remaining)+" left"):String("Estimating time");
                    status.setText(String(deepProgressState.points)+"/"+String(deepExpectedPoints)+" settings saved"+(deepReusedPoints>0?" ("+String(deepReusedPoints)+" reused)":String{})+" | "+duration(elapsed)+" elapsed | "+eta,dontSendNotification);
                    const auto totalTests=deepExpectedPoints*deepTestsPerPoint;
                    const auto partialUnits=deepProgressState.units-deepProgressState.points*(deepRawPerPoint+deepTestsPerPoint+1);
                    const auto testsDone=deepProgressState.points*deepTestsPerPoint+std::clamp(partialUnits-deepRawPerPoint,0,deepTestsPerPoint);
                    String counts=totalTests>0?String(testsDone)+"/"+String(totalTests)+" tests | ":String{};
                    deepProgressLabel.setText(counts+String::fromUTF8(deepProgressState.phase.c_str()),dontSendNotification);
                }
            }
            pollOfflineImd();return;
        }
        auto now=Time::getMillisecondCounterHiRes();
        if(cancelRequested)return;
        if(softCancelAt>0&&now-softCancelAt>4000){softCancelAt=0;cancelActive("Measurement stop timed out");return;}
        if(!sessionReady&&now-workerStartedAt>30000){cancelActive("Editor startup timed out");return;}
        if(sessionClosing&&closeRequestedAt>0&&now-closeRequestedAt>10000){cancelActive("Editor close timed out");return;}
        if(sessionPending){
            if(sessionMode==9&&imdRun.getSelectedId()!=1){
                // Consume only the latest completed atomic snapshot, not every intermediate redraw.
                File latest;
                for(int i=imdProgressSeen+1;i<=1000;++i){
                    auto f=sessionDir.getChildFile("imd-progress-"+String(i));
                    if(!f.existsAsFile())break;
                    latest=f;imdProgressSeen=i;
                }
                if(latest!=File{}){
                    imdLastProgress=now;imdProgressData=latest.loadFileAsString();
                }
                if(imdProgressSeen!=imdRendered&&now-imdLastPaint>=250){
                    imdLastPaint=now;imdRendered=imdProgressSeen;handleImd(Result{0,imdProgressData});
                }
                if(now-imdLastProgress>30000||now-lastRequest>(imdRun.getSelectedId()>=4?540000:180000)){cancelActive("IMD sweep timed out");return;}
            }
            double limit=sessionMode==9?(imdRun.getSelectedId()==1?30000:imdRun.getSelectedId()>=4?540000:180000):sessionMode==4?300000:sessionMode==3&&(frequencySweepSelected()||spectrogramSelected()||distortionMapSelected())?540000:sessionMode==3||sessionMode==6||sessionMode==10||sessionMode==11||sessionMode==12||sessionMode==2&&linearMethod.getSelectedId()==1?120000:30000;
            if(now-lastRequest>limit){cancelActive("Measurement timed out");return;}
            if(sessionMode==9&&now-lastRequest>1000&&imdProgressSeen==0&&softCancelAt==0)status.setText("IMD running ("+String((now-lastRequest)/1000.,1)+" s) - Cancel if needed",dontSendNotification);
        }
        auto meterError=sessionDir.getChildFile("meter_error");
        if(meterError.existsAsFile()){diagnostic("METER ERROR",currentPath+" | "+meterError.loadFileAsString());log.setText("Meter processing stopped: "+meterError.loadFileAsString(),false);meterError.deleteFile();driveMeters.setToggleState(false,dontSendNotification);}
        if(!sessionReady&&sessionDir.getChildFile("ready").existsAsFile()){
            sessionReady=true;diagnostic("EDITOR READY",stageEditing?stageEditorTitle:currentPath+" | "+types.getText());setBusy(true);status.setText("Plugin open - measuring...",dontSendNotification);
            if(stageEditing)status.setText(stageEditorTitle+" - close UI to save",dontSendNotification);else if(liveChain)status.setText("Live chain ready - edit any stage, then Measure",dontSendNotification);else requestSession();
        }
        auto response=sessionDir.getChildFile("response");
        if(sessionPending&&response.existsAsFile()){
            std::optional<std::string> message;
            try{message=opa::consumeMailbox(std::filesystem::u8path(response.getFullPathName().toStdString()),32*1024*1024);}
            catch(const std::exception& e){diagnostic("MAILBOX READ ERROR",String(e.what()));cancelActive("Invalid editor response");return;}
            if(!message)return;
            auto data=String::fromUTF8(message->data(),static_cast<int>(message->size()));
            if(!data.startsWith("ok\n")&&!data.startsWith("error\n")){
                diagnostic("MAILBOX INVALID RESPONSE","bytes="+String(static_cast<int>(message->size())));cancelActive("Invalid editor response");return;
            }
            sessionPending=false;lastSessionResult=Time::getMillisecondCounterHiRes();softCancelAt=0;sessionDir.getChildFile("stop-measurement").deleteFile();
            auto body=data.fromFirstOccurrenceOf("\n",false,false);
            Result r{data.startsWith("ok\n")?0:1,body};
            diagnosticResult("Session measurement | "+currentPath,r);
            if(sessionMode==2)handleResponse(std::move(r));
            else if(sessionMode==4)handleDynamics(std::move(r));
            else if(sessionMode==10)handleStereo(std::move(r));
            else if(sessionMode>=6)handleAdvanced(std::move(r),sessionMode);
            else if(sessionMode==3){
                handleSweep(std::move(r));
            }else handleMeasurement(std::move(r));
            if(!valid){diagnostic("MEASUREMENT INVALID",currentPath+" | "+status.getText());autoRefresh.setToggleState(false,dontSendNotification);}
            setBusy(true);
            if(sessionMode==9)diagnostic("IMD IDLE","Live editor | measure="+String(measure.isEnabled()?1:0)+" tabs="+String(linearTab.isEnabled()?1:0)+" export="+String(exportCsv.isEnabled()?1:0)+" | "+status.getText());
        }
        if(!stageEditing&&!liveChain&&!workflowTest&&(!linear()||linearMethod.getSelectedId()!=1)&&autoRefresh.getToggleState()&&!sessionPending&&!sessionClosing&&analysis.getSelectedId()<=2&&!extendedScope()&&
            autoRefreshMayRun()&&Time::getMillisecondCounterHiRes()-lastSessionResult>(linear()&&linearMethod.getSelectedId()==3?500:1500))requestSession();
    }
    void closeSession(){
        if(!sessionRunning)return;
        if(sessionDir.getChildFile("close").replaceWithText("close\n")){
            diagnostic("EDITOR CLOSE REQUEST",stageEditing?stageEditorTitle:currentPath);sessionClosing=true;closeRequestedAt=Time::getMillisecondCounterHiRes();autoRefresh.setToggleState(false,dontSendNotification);
            status.setText("Closing editor after current measurement...",dontSendNotification);setBusy(true);
        }
    }
    void editSelected(){
        if(hardwareMode())return;
        if(sessionReady&&!sessionClosing){if(!sessionDir.getChildFile("raise").replaceWithText("show"))status.setText("Could not request editor focus",dontSendNotification);return;}
        if(types.getSelectedId()<=0||busy)return;
        auto key=pluginKey();
        sessionDir=stateDirectory.getChildFile(Uuid().toString());
        if(sessionDir.createDirectory().failed()){status.setText("Cannot create session directory",dontSendNotification);return;}
        auto it=savedStates.find(key);
        // A worker may fail or be killed during save. Never give it the only committed snapshot.
        auto file=stateDirectory.getChildFile(Uuid().toString()+".state");
        if(it!=savedStates.end()&&it->second.existsAsFile()&&!it->second.copyFileTo(file)){
            sessionDir.deleteRecursively();status.setText("Cannot copy last saved settings - see Logs",dontSendNotification);return;
        }
        diagnostic("EDITOR STATE",libraryStateDescription(key));
        bool isClap=clap();
        StringArray args{isClap?"--session-clap":"--session-vst3",currentPath,String(types.getSelectedId()-1),sessionDir.getFullPathName()};
        if(isClap){appendPluginSettings(args);args.add("--save-state");args.add(file.getFullPathName());}else args.add(file.getFullPathName());
        sessionRunning=true;sessionReady=false;sessionPending=false;sessionClosing=false;lastRequest=0;editorFailure.clear();
        autoRefresh.setToggleState(false,dontSendNotification);
        launch("Opening native plugin editor...",supervised(tool(),args,workflowTest?20000:600000),workflowTest?25000:605000,
            [this,key,file,isClap](Result r){
                auto wasReady=sessionReady;stopTimer();sessionRunning=false;sessionReady=false;sessionPending=false;sessionClosing=false;driveMeters.setToggleState(false,dontSendNotification);
                autoRefresh.setToggleState(false,dontSendNotification);sessionDir.deleteRecursively();
        bool saved=r.code==0&&file.existsAsFile()&&field(r.output,"state_saved")=="1";
                if(saved){auto previous=savedStates.find(key);if(previous!=savedStates.end()&&previous->second!=file)previous->second.deleteFile();savedStates[key]=file;failedLibraryStates.erase(key);if(isClap)overrides.erase(key);}
                else {file.deleteFile();if(wasReady)failedLibraryStates.insert(key);}
                diagnostic("EDITOR STATE RESULT",libraryStateDescription(key));
                log.setText(r.output,false);
                if(queuedAddChain>=0){
                    auto target=queuedAddChain;queuedAddChain=-1;
                    if(saved){chainChoice.setSelectedId(target+1,dontSendNotification);addChainStage();}
                    else{status.setText("Could not save plugin settings - stage not added. See Logs.",dontSendNotification);diagnostic("CHAIN ADD FAILED",currentPath+" | "+r.output);}
                    refreshLayout();return;
                }
                if(queuedPath.isNotEmpty()){auto next=queuedPath;queuedPath.clear();activatePath(next);return;}
                if(r.code!=0){
                    auto lines=StringArray::fromLines(r.output);lines.removeEmptyStrings();
                    editorFailure=lines.isEmpty()?"editor exited with status "+String(r.code):lines[lines.size()-1].substring(0,180);
                    status.setText("Editor failed: "+editorFailure,dontSendNotification);
                    if(!wasReady&&!workflowTest&&r.code!=130){startMeasurement(false);return;}
                }else status.setText(saved?"Plugin UI closed - settings retained":"Plugin UI closed - "+libraryStateDescription(key),dontSendNotification);
                refreshLayout();
            });
        startTimer(40);
    }
    void applySelectedParam(){
        auto i=paramChoice.getSelectedId()-1;if(i<0||i>=static_cast<int>(parameters.size()))return;
        auto p=parameters[static_cast<std::size_t>(i)];
        auto raw=paramValue.getText().trim().toStdString();std::size_t used=0;double value;
        try{value=std::stod(raw,&used);}catch(...){status.setText("Enter a valid numeric parameter value",dontSendNotification);return;}
        if(used!=raw.size()||!std::isfinite(value)||value<p.min||value>p.max){
            status.setText("Value outside parameter range",dontSendNotification);return;
        }
        auto key=pluginKey();auto proposed=overrides[key];proposed[p.id]=String(raw);
        StringArray args{"--params",currentPath,String(types.getSelectedId()-1)};
        auto state=savedStates.find(key);if(state!=savedStates.end()&&state->second.existsAsFile()){args.add("--state");args.add(state->second.getFullPathName());}
        for(auto& [id,v]:proposed){args.add("--param");args.add(id);args.add(v);}
        launch("Checking parameter change...",supervised(tool(),args,30000),35000,
            [this,key,proposed=std::move(proposed),i,value](Result r){
                if(r.code==0&&field(r.output,"params_end")=="1"){
                    overrides[key]=proposed;parameters[static_cast<std::size_t>(i)].value=value;clearResult();
                    status.setText("Parameter saved for this session; measure to apply",dontSendNotification);
                }else{log.setText(r.output,false);status.setText("Plugin rejected parameter change",dontSendNotification);}
            });
    }
    void syncHardware(){
        disarmHardware();if(!hardwareMode()){setBusy(busy);return;}
        if(hardwareWindow){auto s=hardwareWindow->view().spec();auto sr=static_cast<int>(std::llround(s.sampleRate)),bs=static_cast<int>(s.blockSize);if(sr>0){if(rate.indexOfItemId(sr)<0)rate.addItem(formatHz(sr),sr);rate.setSelectedId(sr,dontSendNotification);}if(bs>0){if(block.indexOfItemId(bs)<0)block.addItem(String(bs)+" samples",bs);block.setSelectedId(bs,dontSendNotification);}}
        if(analysis.getSelectedId()==8){if(hardwareNullAReady||valid)clearResult();}else if(valid&&hardwareWindow&&!hardwareWindow->view().hasRaw())clearResult();
        bool stereo=hardwareWindow&&hardwareWindow->view().stereoEnabled();for(auto* c:{&scopeChannel,&dynamicChannel,&spectrogramChannel,&noiseChannel,&reverbChannel}){for(int id=2;id<=5;++id)c->setItemEnabled(id,stereo);if(!stereo)c->setSelectedId(1,dontSendNotification);}reverbChannel.setItemEnabled(6,stereo);reverbChannel.setItemEnabled(7,stereo);if(!stereo&&analysis.getSelectedId()==10)analysis.setSelectedId(2,dontSendNotification);
        nullChannels.setItemEnabled(2,stereo);sweepBasis.setItemEnabled(2,stereo);sweepBasis.setItemEnabled(3,stereo);if(!stereo){nullChannels.setSelectedId(1,dontSendNotification);sweepBasis.setSelectedId(1,dontSendNotification);}
        details.setText(stereo?"External hardware (stereo)":"External hardware (mono)",dontSendNotification);status.setText(hardwareWindow&&hardwareWindow->view().calibrated()?"Hardware calibrated - arm before each measurement":"Open Hardware settings, apply route and calibrate",dontSendNotification);refreshLayout();setBusy(busy);
    }
    void showHardwareSettings(){
        if(busy)return;disarmHardware();if(hardwareNullAReady)clearResult();
        if(!hardwareWindow){hardwareWindow=std::make_unique<opa::HardwareWindow>([safe=Component::SafePointer<MainView>(this)]{if(auto* self=safe.getComponent())self->syncHardware();});}
        else{hardwareWindow->setVisible(true);hardwareWindow->toFront(true);}setBusy(busy);
    }
    void restrictHardwareOptions(bool active){
        if(!active){nullChannels.setItemEnabled(2,true);sweepBasis.setItemEnabled(2,true);sweepBasis.setItemEnabled(3,true);}
        for(int id:{1,2,4})sweepKind.setItemEnabled(id,true);
        dynamicsRun.setItemEnabled(1,!active);for(int id=2;id<=5;++id)imdRun.setItemEnabled(id,true);noiseMode.setItemEnabled(3,true);
        for(int i=0;i<mapHigh.getNumItems();++i){auto v=mapHigh.getItemId(i);mapHigh.setItemEnabled(v,!active||v<=89);}if(active&&mapHigh.getSelectedId()>89)mapHigh.setSelectedId(86,dontSendNotification);
        for(auto* c:{&scopeChannel,&dynamicChannel,&spectrogramChannel,&noiseChannel,&reverbChannel}){for(int id=2;id<=5;++id)c->setItemEnabled(id,!active);if(active)c->setSelectedId(1,dontSendNotification);}
        reverbChannel.setItemEnabled(6,!active);reverbChannel.setItemEnabled(7,!active);
        for(int id=0;id<level.getNumItems();++id){auto v=level.getItemId(id);level.setItemEnabled(v,!active||v<=89);}
        for(int id=0;id<dynamicHigh.getNumItems();++id){auto v=dynamicHigh.getItemId(id);dynamicHigh.setItemEnabled(v,!active||v<=89);}
        if(active){sweepKind.setSelectedId(3,dontSendNotification);if(dynamicsRun.getSelectedId()==1)dynamicsRun.setSelectedId(2,sendNotificationSync);if(dynamicHigh.getSelectedId()>89)dynamicHigh.setSelectedId(89,dontSendNotification);imdRun.setSelectedId(1,dontSendNotification);if(noiseMode.getSelectedId()==3)noiseMode.setSelectedId(1,sendNotificationSync);}
    }
    void changeHardwareTarget(){
        if(busy)return;hardwareDeep.reset();clearResult();plot.clearHold();disarmHardware();
        if(hardwareMode()){
            savedPluginRate=rate.getSelectedId();savedPluginBlock=block.getSelectedId();savedPluginLevel=level.getSelectedId();savedPluginMethod=linearMethod.getSelectedId();chainsOpen=false;chainsButton.setToggleState(false,dontSendNotification);
            analysis.setSelectedId(2,dontSendNotification);linearMethod.setSelectedId(3,dontSendNotification);level.setSelectedId(65,dontSendNotification);restrictHardwareOptions(true);syncHardware();if(!hardwareWindow)showHardwareSettings();
        }else{
            restrictHardwareOptions(false);if(hardwareWindow&&hardwareWindow->isVisible())hardwareWindow->closeButtonPressed();rate.setSelectedId(savedPluginRate,dontSendNotification);block.setSelectedId(savedPluginBlock,dontSendNotification);level.setSelectedId(savedPluginLevel,dontSendNotification);linearMethod.setSelectedId(savedPluginMethod,dontSendNotification);
            details.setText(currentPath.isEmpty()?"Choose a plugin from the library":File(currentPath).getFileNameWithoutExtension()+" | "+(clap()?"CLAP":"VST3"),dontSendNotification);status.setText("Plugin measurement target",dontSendNotification);refreshLayout();setBusy(busy);
        }
    }
    void startHardwareNull(){
        if(busy||!hardwareWindow||hardwareWindow->isVisible()||!hardwareArm.getToggleState())return;
        auto& view=hardwareWindow->view();if(!view.canMeasure()||hardwareArmedRoute!=view.route()){syncHardware();return;}
        disarmHardware();bool second=hardwareNullAReady;
        try{
            if(second&&(hardwareNullRoute!=view.route()||hardwareNullDelayL!=view.calibrationDelay()||hardwareNullDelayR!=view.rightCalibrationDelay()))throw std::runtime_error("Hardware calibration changed - reset A/B");
            if(!second){
                clearResult();captureMetadata(false);measurementMeta.erase("state_source");measurementMeta["format"]="External hardware";measurementMeta["hardware_route"]=view.route().toStdString();measurementMeta["hardware_null"]="two manual passes; identical excitation; no converter subtraction or automatic DUT delay fit";
                hardwareNullRoute=view.route();hardwareNullDelayL=view.calibrationDelay();hardwareNullDelayR=view.stereoEnabled()?view.rightCalibrationDelay():0;
                measurementMeta["hardware_loopback_delay_samples"]=std::to_string(hardwareNullDelayL);measurementMeta["hardware_right_loopback_delay_samples"]=std::to_string(hardwareNullDelayR);
                auto spec=view.spec();auto peak=std::pow(10.,(level.getSelectedId()-101)/20.);buildNullInput(spec,peak);
                measurementMeta["signal"]=nullSignal.getText().toStdString();measurementMeta["null_channels"]=nullInput.right.empty()?"1":"2";measurementMeta["duration_seconds"]=std::to_string(nullDuration.getSelectedId());if(nullSignal.getSelectedId()==7){measurementMeta["input_file"]=importedWav.getFileName().toStdString();measurementMeta.erase("requested_peak_dbfs");measurementMeta.erase("duration_seconds");}
                nullDescription="External hardware A/B | "+view.route();
            }
            status.setText(second?"Capturing hardware B...":"Capturing hardware A...",dontSendNotification);setBusy(true);
            view.startNullCapture(nullInput,[safe=Component::SafePointer<MainView>(this),second](bool ok,opa::NullAudio data,String message){if(auto* self=safe.getComponent()){
                self->setBusy(false);
                if(!ok){self->status.setText(message,dontSendNotification);self->setBusy(false);return;}
                if(!second){self->nullA=std::move(data);self->hardwareNullAReady=true;self->setSource("Hardware A captured");self->status.setText("A captured. Leave settings unchanged for repeatability, or adjust DUT; re-arm and Capture B.",dontSendNotification);self->setBusy(false);}
                else{self->nullB=std::move(data);self->hardwareNullAReady=false;self->showNullResult();self->setBusy(false);}
            }});setBusy(busy);
        }catch(const std::exception& e){status.setText(String(e.what()),dontSendNotification);setBusy(false);}
    }
    void startHardwareMeasurement(){
        if(analysis.getSelectedId()==8){startHardwareNull();return;}
        if(busy||!hardwareWindow||hardwareWindow->isVisible()||!hardwareArm.getToggleState())return;
        auto& view=hardwareWindow->view();if(!view.canMeasure()||hardwareArmedRoute!=view.route()){syncHardware();return;}
        disarmHardware();clearResult();plot.clearHold();editorFailure.clear();
        try{
            int mode=analysis.getSelectedId();if(!hardwareTabSupported(mode))throw std::runtime_error("Hardware mode not yet supported");
            if(mode==4&&!extendedDynamics())throw std::runtime_error("Hardware Dynamics requires Continuous ramp or Configurable step");
            auto args=settings();auto s=view.spec();args.set(0,String(static_cast<int>(s.sampleRate)));args.set(1,String(static_cast<int>(s.blockSize)));
            if(extendedScope())appendScope(args);if(mode==3)appendSweep(args);if(mode==4)appendDynamics(args);if(mode==5)args.add("aliasing");if(mode==6)args.add("hammerstein");if(mode==9)appendImd(args);if(mode==10)args.add(stereoMethod.getSelectedId()==1?"stereo-broadband":"stereo");if(mode==11)appendNoise(args);if(mode==12)appendReverb(args);
            std::vector<std::string> opts;for(auto& arg:args)opts.push_back(arg.toStdString());auto settings=opa::parseSettings(opts);
            if(!view.stereoEnabled()&&(settings.stereo||settings.scopeChannel||settings.dynamicsChannel||settings.spectrogramChannel||settings.noiseChannel||settings.reverbChannel||settings.frequencyBasis||settings.mapChannel))throw std::runtime_error("Apply and calibrate a stereo route first");
            if(settings.fftSize>65536)throw std::runtime_error("Hardware FFT limit is 65536");
            if(settings.distortionMap&&settings.mapHigh>-12)throw std::runtime_error("Hardware map high level must be at or below -12 dBFS");
            captureMetadata(false);measurementMeta.erase("state_source");measurementMeta["plugin"]="External hardware";measurementMeta["type"]="External hardware";measurementMeta["format"]="Audio interface";measurementMeta["hardware_route"]=view.route().toStdString();measurementMeta["hardware_loopback_delay_samples"]=std::to_string(view.calibrationDelay());measurementMeta["hardware_right_loopback_delay_samples"]=std::to_string(view.rightCalibrationDelay());measurementMeta["hardware_correction"]=mode==2?"left route loopback-relative complex transfer":"per-return integer roundtrip delay only; converter gain, noise and distortion retained; cross-path timing assumes equal send delays";measurementMeta["hardware_reset"]="one second silence instead of physical reset";if(opa::isHardwareSweep(settings)){measurementMeta["hardware_sweep"]="bounded independent real-time points; raw sweep audio not retained";measurementMeta["hardware_max_level_dbfs"]="-12";}
            setSource("External hardware | "+view.route());status.setText("Planning hardware capture - output starts after validation",dontSendNotification);setBusy(true);
            view.startMeasurement(settings,mode==2,[safe=Component::SafePointer<MainView>(this),mode](bool ok,String output,String message){if(auto* self=safe.getComponent()){
                self->setBusy(false);if(!ok){self->clearResult();self->status.setText(message,dontSendNotification);self->setBusy(false);return;}
                Result r{0,std::move(output)};if(mode==2)self->handleResponse(std::move(r));else if(mode==3)self->handleSweep(std::move(r));else if(mode==4)self->handleDynamics(std::move(r));else if(mode==10)self->handleStereo(std::move(r));else if(mode>=6)self->handleAdvanced(std::move(r),mode);else self->handleMeasurement(std::move(r));
                if(self->valid){self->status.setText(mode==2?"Hardware complete | left loopback-relative transfer":"Hardware complete | loopback delay removed; converter response retained",dontSendNotification);self->setSource("External hardware | "+self->hardwareWindow->view().route());if(mode!=6)self->log.setText(mode==2?"Left route loopback-relative magnitude and phase. Integer converter delay removed.":"Common DSP analysis of measured hardware return. Each return aligned by its own direct-loopback roundtrip delay; no converter gain/noise/distortion subtraction. Cross-path timing assumes equal send delays. Physical reset replaced by silence.",false);}self->setBusy(false);
            }},[safe=Component::SafePointer<MainView>(this)](String progress){if(auto* self=safe.getComponent())self->status.setText(progress,dontSendNotification);});setBusy(busy);
        }catch(const std::exception& e){status.setText(String::fromUTF8(e.what()),dontSendNotification);setBusy(false);}
    }
    void startMeasurement(bool ref){
        if(hardwareMode()){if(!ref)startHardwareMeasurement();return;}
        if(analysis.getSelectedId()==8){if(!ref)startNull();return;}
        if(busy&&!sessionRunning)return;
        if(sessionRunning){if(!ref&&stageEditing&&sessionReady&&!sessionClosing&&!sessionPending){measureAfterStageSave=true;closeSession();if(!sessionClosing)measureAfterStageSave=false;}else if(!ref&&!stageEditing)requestSession();return;}
        if(!ref&&chainTarget()){measureSelectedChain();return;}
        if(!ref)diagnostic("STATE SELECTION",libraryStateDescription(pluginKey()));
        if(ref)editorFailure.clear();clearResult();captureMetadata(ref);bool isLinear=linear();
        StringArray args;
        if(ref)args.add(isLinear?"--linear-reference":"--reference");
        else {args.add(isLinear?(clap()?"--linear-clap":"--linear-vst3"):(clap()?"--clap":"--vst3"));args.add(currentPath);args.add(String(types.getSelectedId()-1));}
        args.addArray(settings());
        if(isLinear&&linearMethod.getSelectedId()==1)args.add("steady");
        if(isLinear&&linearMethod.getSelectedId()==3)args.add("broadband");
        bool sweep=analysis.getSelectedId()==3,dyn=analysis.getSelectedId()==4;
        if(extendedScope())appendScope(args);
        if(sweep)appendSweep(args);
        if(analysis.getSelectedId()==5)args.add("aliasing");
        auto advancedMode=analysis.getSelectedId();if(advancedMode==6)args.add("hammerstein");if(advancedMode==7)args.add("performance");if(advancedMode==9)appendImd(args);if(advancedMode==10)args.add(stereoMethod.getSelectedId()==1?"stereo-broadband":"stereo");if(advancedMode==11)appendNoise(args);if(advancedMode==12)appendReverb(args);
        if(dyn)appendDynamics(args);
        if(!ref){appendPluginSettings(args);if(!clap()&&showMeasureEditors.getToggleState())args.add("--show-measurement-editors");}
        bool progressive=advancedMode==9&&imdRun.getSelectedId()!=1;
        if(progressive){
            offlineImdDir=stateDirectory.getChildFile("imd-"+Uuid().toString());
            if(offlineImdDir.createDirectory().failed()){offlineImdDir=File{};status.setText("Cannot create IMD progress directory",dontSendNotification);return;}
            offlineImdSeen=imdRendered=-1;offlineImdSnapshot.clear();offlineImdFinalAt=imdLastPaint=0;offlineImdProgressAt=Time::getMillisecondCounterHiRes();
            args.add("--imd-progress-dir");args.add(offlineImdDir.getFullPathName());
        }
        int timeout=dyn?300000:(frequencySweepSelected()||spectrogramSelected()||distortionMapSelected())?540000:advancedMode==9&&imdRun.getSelectedId()!=1?(imdRun.getSelectedId()>=4?540000:180000):sweep||advancedMode==6||advancedMode==10||advancedMode==11||advancedMode==12||(isLinear&&linearMethod.getSelectedId()==1)?120000:30000;
        launch("Measuring in isolated worker...",supervised(ref?"opa_probe":tool(),args,timeout),timeout+5000,
            [this,isLinear,sweep,dyn,advancedMode](Result r){
                if(isLinear)handleResponse(std::move(r));
                else if(dyn)handleDynamics(std::move(r));
                else if(advancedMode==10)handleStereo(std::move(r));
                else if(advancedMode>=6)handleAdvanced(std::move(r),advancedMode);
                else if(sweep){
                    handleSweep(std::move(r));
                }else handleMeasurement(std::move(r));
            });
        if(progressive){if(busy)startTimer(80);else{offlineImdDir.deleteRecursively();offlineImdDir=File{};}}
    }
    void handleNoise(Result r){
        if(r.code!=0||field(r.output,"noise_end")!="1"){clearResult();status.setText("Noise capture failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        try{
            auto mode=field(r.output,"noise_mode").getIntValue(),n=field(r.output,"noise_fft").getIntValue(),rows=field(r.output,"noise_rows").getIntValue();
            if(mode<0||mode>2||n<1024||n>65536||!std::has_single_bit(static_cast<unsigned>(n))||rows!=(mode==2?(hardwareMode()?5:7):1))throw std::runtime_error("Invalid noise metadata");
            noisePlot.load(r.output,mode,mode==2?rows:n/2+1);updateNoiseDisplay();
            StringArray summary,peaks;int seen=0;
            for(auto& line:StringArray::fromLines(r.output)){
                if(line.startsWith("noise_summary=")){summary=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");++seen;}
                if(line.startsWith("noise_peak=")){auto q=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");if(q.size()==2)peaks.add(String(q[0].getDoubleValue(),2)+" Hz: "+String(q[1].getDoubleValue(),2)+" dBFS/Hz");}
            }
            if(seen!=rows||summary.size()!=7)throw std::runtime_error("Incomplete noise summary");
            gain=mode==2?"N/A":String(summary[2].getDoubleValue(),2)+" dBFS";thd=mode==2?"N/A":String(summary[3].getDoubleValue(),8);thdn=mode==1&&summary[6].getIntValue()?String(summary[5].getDoubleValue(),2)+" dB":"N/A";
            latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
            auto desc=field(r.output,"noise_averages")+" averages | "+String(field(r.output,"sample_rate").getDoubleValue()/n,3)+" Hz/bin | "+opa::ScopeView::channelName(field(r.output,"noise_channel").getIntValue());
            noisePlot.setSummary(desc+(peaks.isEmpty()?String{}:" | strongest peak "+peaks[0]));
            measurementMeta["analysis"]=mode==0?"Silent input noise":mode==1?"Driven nonrepeatable noise":"Driven noise level sweep";measurementMeta["noise_method"]=mode==0?"Hann averaged AC power PSD":"Phase-aligned Hann complex-spectrum variance";if(mode!=1)measurementMeta.erase("requested_peak_dbfs");if(mode==0)measurementMeta.erase("requested_tone_hz");
            valid=true;recordResult(r.output);status.setText("Noise complete | "+desc,dontSendNotification);
            log.setText(String(mode==0?"Silent input: AC PSD including hum; per-frame DC removed.":"Driven: nonrepeatable component from complex spectrum variance; repeatable harmonic distortion and repeatable spurs cancel, modulation may remain.")+"\nRMS integrates PSD; carrier ratio is not THD+N. Peak candidates:\n"+peaks.joinIntoString("\n"),false);repaint();
        }catch(const std::exception& ex){clearResult();status.setText("Noise invalid: "+String(ex.what()),dontSendNotification);diagnostic("NOISE INVALID",String(ex.what()));}
    }
    void exportReverb(){
        auto snapshot=reverbPlot.data();if(!snapshot)return;
        exportChooser=std::make_unique<FileChooser>("Export every measured impulse sample",File::getSpecialLocation(File::userDocumentsDirectory).getChildFile("reverb-impulse.csv"),"*.csv");
        exportChooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,[safe=Component::SafePointer<MainView>(this),snapshot](const FileChooser& fc){if(auto* self=safe.getComponent()){
            auto file=fc.getResult();if(file==File{})return;if(!file.hasFileExtension("csv"))file=file.withFileExtension("csv");
            try{std::ofstream out(std::filesystem::u8path(file.getFullPathName().toStdString()),std::ios::binary|std::ios::trunc);out.imbue(std::locale::classic());opa::writeReverbCsv(*snapshot,out);out.close();if(!out)throw std::runtime_error("CSV close failed");self->status.setText("Full impulse CSV saved",dontSendNotification);}catch(const std::exception& ex){self->status.setText("Export failed: "+String(ex.what()),dontSendNotification);}
        }});
    }
    void exportReverbWav(){
        auto snapshot=reverbPlot.data();if(!snapshot)return;
        opa::IrWavOptions options{irNormalize.getToggleState(),irTrim.getToggleState(),irLatency.getToggleState()};
        auto name=snapshot->channels()==4?"ir-true-stereo-LL-LR-RL-RR.wav":snapshot->channels()==2?"ir-stereo.wav":"ir-mono.wav";
        exportChooser=std::make_unique<FileChooser>("Export convolution impulse response (float32 WAV)",File::getSpecialLocation(File::userDocumentsDirectory).getChildFile(name),"*.wav");
        exportChooser->launchAsync(FileBrowserComponent::saveMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::warnAboutOverwriting,[safe=Component::SafePointer<MainView>(this),snapshot,options](const FileChooser& fc){if(auto* self=safe.getComponent()){
            auto file=fc.getResult();if(file==File{})return;if(!file.hasFileExtension("wav"))file=file.withFileExtension("wav");
            try{opa::writeIrWav(nativePath(file),*snapshot,options);self->status.setText("IR WAV saved | "+String(static_cast<int>(snapshot->channels()))+" channel(s)",dontSendNotification);}catch(const std::exception& e){self->status.setText("IR export failed: "+String(e.what()),dontSendNotification);}
        }});
    }
    void selectReverbPath(){
        auto snapshot=reverbPlot.data();int i=reverbPath.getSelectedId()-1;if(!snapshot||i<0||static_cast<std::size_t>(i)>=snapshot->channels())return;
        try{reverbPlot.selectPath(static_cast<std::size_t>(i));auto& bands=reverbPlot.bands();
            auto fit=[](double x){return x<0?String("N/A"):String(x,3)+" s";};gain=fit(bands[0].fit[0].seconds);thd=fit(bands[0].fit[1].seconds);thdn=fit(bands[0].fit[2].seconds);
            measurementMeta["reverb_path"]=snapshot->pathName(i);std::ostringstream out;out.imbue(std::locale::classic());opa::emitReverbDecay(bands,snapshot->rate,snapshot->hop,out);recordResult(String::fromUTF8(out.str().c_str()));updateReverbDisplay();repaint();
        }catch(const std::exception& e){status.setText("IR path analysis failed: "+String(e.what()),dontSendNotification);}
    }
    void handleReverb(Result r){
        if(r.code!=0||field(r.output,"reverb_end")!="1"){clearResult();status.setText("Reverb capture failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        try{
            opa::ReverbCapture s;auto n=field(r.output,"reverb_samples").getLargeIntValue(),hop=field(r.output,"reverb_hop").getLargeIntValue();int bands=field(r.output,"reverb_bands").getIntValue();
            s.rate=field(r.output,"sample_rate").getDoubleValue();s.peak=field(r.output,"reverb_peak").getDoubleValue();s.channel=field(r.output,"reverb_channel").getIntValue();s.sweepSeconds=field(r.output,"reverb_sweep_seconds").getDoubleValue();int channels=std::max(1,field(r.output,"reverb_channels").getIntValue());s.latency=static_cast<std::size_t>(field(r.output,"latency_samples").getLargeIntValue());
            if(n<1||n>static_cast<int64>(opa::reverbMaxSamples)||hop<1||hop>n||bands<1||bands>10||!std::isfinite(s.rate)||s.rate<8000||s.rate>384000||s.channel<0||s.channel>6||channels!=(s.channel==5?2:s.channel==6?4:1)||n>static_cast<int64>(opa::reverbMaxSamples/channels)||(s.sweepSeconds!=0&&s.sweepSeconds!=2&&s.sweepSeconds!=5)||!std::isfinite(s.peak)||s.peak<=0||s.peak>1)throw std::runtime_error("Invalid reverb metadata");
            auto version=field(r.output,"reverb_version");if(version!="1"&&version!="2")throw std::runtime_error("Unsupported reverb version");s.stimulusOrigin=version=="2";
            if(s.stimulusOrigin&&field(r.output,"reverb_time_origin")!="stimulus_launch")throw std::runtime_error("Invalid IR time origin");
            s.hop=static_cast<std::size_t>(hop);auto raw=r.output.toStdString();s.impulse=opa::decodeReverbRaw(raw,static_cast<std::size_t>(n));for(int c=1;c<channels;++c)s.extra.push_back(opa::decodeReverbRaw(raw,static_cast<std::size_t>(n),static_cast<std::size_t>(c)));
            std::string clean;clean.reserve(1500000);for(auto& line:StringArray::fromLines(r.output)){
                if(line.startsWith("reverb_raw"))continue;clean+=line.toStdString();clean+='\n';
                if(!line.startsWith("reverb_fit=")&&!line.startsWith("reverb_decay="))continue;
                auto row=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
                auto value=[&](int i){auto x=row[i].getDoubleValue();if(!std::isfinite(x))throw std::runtime_error("Non-finite decay data");return x;};
                if(line.startsWith("reverb_fit=")){
                    if(row.size()!=9||s.bands.size()>=static_cast<std::size_t>(bands))throw std::runtime_error("Invalid decay fit");opa::DecayBand b;b.hz=value(0);b.energy=value(1);b.tailDb=value(2);if(b.hz<0||(!s.bands.empty()&&b.hz<=s.bands.back().hz))throw std::runtime_error("Invalid decay band");for(int j=0;j<3;++j)b.fit[j]={value(3+2*j),value(4+2*j)};s.bands.push_back(std::move(b));
                }else{
                    if(row.size()!=3||s.bands.empty()||value(0)!=s.bands.back().hz)throw std::runtime_error("Invalid decay row");auto& b=s.bands.back();auto t=value(1),expected=b.db.size()*s.hop/s.rate;if(std::abs(t-expected)>1e-8||b.db.size()>=static_cast<std::size_t>((n+hop-1)/hop))throw std::runtime_error("Invalid decay grid");b.db.push_back(value(2));
                }
            }
            if(s.bands.size()!=static_cast<std::size_t>(bands)||s.bands.front().hz!=0)throw std::runtime_error("Incomplete decay bands");for(auto& b:s.bands)if(b.db.size()!=static_cast<std::size_t>((n+hop-1)/hop))throw std::runtime_error("Incomplete decay curve");
            reverbBand.clear(dontSendNotification);for(std::size_t i=0;i<s.bands.size();++i)reverbBand.addItem(i==0?"Broadband":String(s.bands[i].hz,0)+" Hz",static_cast<int>(i+1));reverbBand.setSelectedId(1,dontSendNotification);
            auto fit=[](double x){return x<0?String("N/A"):String(x,3)+" s";};gain=fit(s.bands[0].fit[0].seconds);thd=fit(s.bands[0].fit[1].seconds);thdn=fit(s.bands[0].fit[2].seconds);latency=String(static_cast<int>(s.latency))+" samples";frequency=formatHz(s.rate);
            auto desc=String(n/s.rate,2)+" s | "+String(bands)+" bands | "+String(n)+" samples";measurementMeta["analysis"]="Reverb impulse and decay";measurementMeta.erase("requested_tone_hz");measurementMeta.erase("fft_samples");measurementMeta["reverb_method"]=s.sweepSeconds?"exponential sweep; regularized deconvolution":"direct impulse";measurementMeta["reverb_time_origin"]=s.stimulusOrigin?"stimulus_launch":"legacy_latency_cropped";measurementMeta["reverb_sweep_seconds"]=std::to_string(s.sweepSeconds);measurementMeta["reverb_channels"]=std::to_string(channels);measurementMeta["reverb_path"]=s.pathName(0);
            reverbPath.clear(dontSendNotification);for(int c=0;c<channels;++c)reverbPath.addItem(String(s.pathName(c)),c+1);reverbPath.setSelectedId(1,dontSendNotification);reverbPath.setEnabled(channels>1);irLatency.setEnabled(s.latency>0&&!s.stimulusOrigin);if(!s.latency||s.stimulusOrigin)irLatency.setToggleState(false,dontSendNotification);
            reverbPlot.setData(std::move(s));updateReverbDisplay();valid=true;recordResult(String::fromUTF8(clean.c_str()));reverbRaw.setEnabled(true);reverbWav.setEnabled(true);status.setText("Reverb complete | "+String(channels)+" ch | "+desc,dontSendNotification);diagnostic("REVERB RESULT",desc);
            log.setText("IR capture at selected amplitude. New captures preserve measured samples from stimulus launch, including pre-latency response. Legacy captures were latency cropped. Sweep mode is regularized band-limited deconvolution, not separate harmonic IRs. Select a measured path for decay analysis. WAV uses unit excitation gain or linked normalization; all paths exported. Backward energy integration; no noise subtraction. EDT fits 0 to -10 dB, T20 -5 to -25, T30 -5 to -35; all extrapolated to 60 dB. N/A for insufficient range, tail margin or linearity. Approximate octave filters can limit very short decay. Use wet-only and enough capture time. Raw CSV retains every float32 output sample.",false);repaint();
        }catch(const std::exception& ex){clearResult();status.setText("Reverb invalid: "+String(ex.what()),dontSendNotification);diagnostic("REVERB INVALID",String(ex.what()));}
    }
    void handleAdvanced(Result r,int mode){
        if(mode==12){handleReverb(std::move(r));return;}
        if(mode==11){handleNoise(std::move(r));return;}
        if(mode==9){handleImd(std::move(r));return;}
        const bool hammer=mode==6;
        if(r.code!=0||field(r.output,hammer?"hammerstein_end":"performance_end")!="1"){
            clearResult();log.setText(r.output,false);status.setText("Advanced analysis failed (status "+String(r.code)+") - see Logs",dontSendNotification);return;
        }
        tonePlot.load(r.output);tonePlot.setMode(hammer?9:10);valid=tonePlot.hasData();
        latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
        if(hammer){
            gain=String(field(r.output,"validation_residual_ratio").getDoubleValue()*100,4)+" %";thd=thdn="N/A";
            if(field(r.output,"hardware_hammerstein")=="1"){
                measurementMeta["hammerstein_method"]="periodic broadband amplitude fit; left send/return only; full complex kernels for u=input/peak";
                measurementMeta.erase("requested_tone_hz");
                log.setText("Hardware Hammerstein: 16 training captures and independent holdout. AC prediction residual "+gain+"; worst period repeatability residual "+String(field(r.output,"hammerstein_worst_period_residual_ratio").getDoubleValue()*100,4)+" %. Converter response retained; high orders may be noise-limited. Export full complex kernels and settings CSV.",false);
            }else log.setText("Generalized Hammerstein model from signed impulse amplitudes; hold-out residual is an interpolation check, not proof of model validity. Orders 1-7.",false);
        }else{
            gain=String(field(r.output,"mean_us").getDoubleValue(),2)+" us";
            thd=String(field(r.output,"p95_us").getDoubleValue(),2)+" us";
            thdn=String(field(r.output,"deadline_percent").getDoubleValue(),2)+" %";
            log.setText("Offline elapsed wall-clock time including adapter overhead, not CPU usage. Peak block: "+field(r.output,"max_us")+" us; prepare: "+field(r.output,"prepare_ms")+" ms",false);
        }
        if(valid)recordResult(r.output);status.setText(valid?"Analysis complete":"No measurement data",dontSendNotification);repaint();
    }
    void handlePairMap(Result r){
        auto completed=field(r.output,"imd_sweep_completed").getIntValue(),count=field(r.output,"imd_sweep_points").getIntValue();
        bool partial=field(r.output,"imd_partial")=="1",stopped=field(r.output,"imd_cancelled")=="1";
        if(field(r.output,"imd_sweep_kind")!="4"){clearResult();status.setText("IMD pair map failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        try{
            imdPairPlot.load(r.output);updatePairDisplay();valid=completed>0;gain=thd=thdn=latency=noValue;frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
            measurementMeta["imd_completion"]=partial?"partial":"complete";measurementMeta["imd_test"]="Frequency x frequency map";measurementMeta.erase("imd_sweep_strategy");measurementMeta.erase("imd_spacing_hz");measurementMeta.erase("imd_level_step_db");measurementMeta.erase("requested_tone_hz");
            if(valid)recordResult(r.output);
            auto desc=String(completed)+"/"+String(count)+" | "+field(r.output,"imd_sweep_valid")+" measured, "+field(r.output,"imd_sweep_skipped")+" skipped";
            status.setText(String(stopped?"IMD pair map cancelled ":partial?(r.code?"IMD pair map interrupted ":"IMD pair map running "):"IMD pair map complete ")+desc,dontSendNotification);
            log.setText("Independent ordered pairs. Total includes unambiguous in-band mixed products orders 2-5 relative to output carrier RSS. Gray: unavailable; dark triangle: not tested; dark gray-blue: pending. "+field(r.output,"imd_error"),false);
            if(!partial||stopped||r.code)diagnostic("IMD PAIR RESULT",desc);repaint();
        }catch(const std::exception& ex){status.setText("IMD pair map invalid: "+String(ex.what()),dontSendNotification);diagnostic("IMD PAIR INVALID",String(ex.what()));}
    }
    void handleImd(Result r){
        if(pairMapSelected()){handlePairMap(std::move(r));return;}
        auto sweepKind=field(r.output,"imd_sweep_kind").getIntValue();
        bool isSweep=sweepKind>0;
        bool partial=field(r.output,"imd_partial")=="1";
        auto completed=field(r.output,"imd_sweep_completed").getIntValue(),count=field(r.output,"imd_sweep_points").getIntValue();
        auto good=field(r.output,"imd_sweep_valid").getIntValue(),skipped=field(r.output,"imd_sweep_skipped").getIntValue();
        auto ended=field(r.output,"imd_end")=="1";
        bool stopped=field(r.output,"imd_cancelled")=="1";
        if(stopped&&completed==0){clearResult();status.setText(sessionRunning?"IMD cancelled before first complete point - editor remains open":"IMD cancelled before first complete point",dontSendNotification);return;}
        if(isSweep&&partial&&good==0&&r.code==0&&sweepKind!=3&&!stopped){
            status.setText("IMD sweep "+String(completed)+"/"+String(count)+" | "+String(skipped)+" skipped",dontSendNotification);return;
        }
        if((!partial&&(r.code!=0||!ended))||(partial&&(!isSweep||good==0&&sweepKind!=3))||(isSweep&&good==0&&sweepKind!=3)){
            clearResult();log.setText(r.output,false);
            auto why=field(r.output,"imd_error");
            if(why.isEmpty()&&isSweep&&good==0)why="No measurable tone pairs; inspect carrier levels, FFT size and skipped points";
            if(why.isEmpty()){auto lines=StringArray::fromLines(r.output);lines.removeEmptyStrings();why=lines.isEmpty()?String("worker exited with status ")+String(r.code):lines[lines.size()-1].substring(0,170);}
            status.setText("IMD failed: "+why,dontSendNotification);diagnostic("IMD FAILURE",r.output);return;
        }
        tonePlot.load(r.output);valid=tonePlot.hasData();
        auto percent=[&](const String& key){auto v=field(r.output,key).getDoubleValue();return v>0&&v<1e-7?String(20*std::log10(v),2)+" dB":String(v*100,8)+" %";};
        gain=good==0&&isSweep?"N/A":percent("imd_second_ratio");thd=good==0&&isSweep?"N/A":percent("imd_third_ratio");thdn=good==0&&isSweep?"N/A":percent("imd_total_ratio");
        latency=field(r.output,"latency_samples")+" samples";
        frequency=formatHz(field(r.output,"imd_f1").getDoubleValue())+" / "+formatHz(field(r.output,"imd_f2").getDoubleValue());
        if(sweepKind==3){if(imdView.getSelectedId()<5)imdView.setSelectedId(5,dontSendNotification);}
        else imdView.setSelectedId(sweepKind==1?3:sweepKind==2?4:1,dontSendNotification);
        measurementMeta["imd_completion"]=partial?"partial":"complete";
        measurementMeta["imd_summary_basis"]=isSweep?"first valid sweep point":"selected pair";
        updateView();if(valid)recordResult(r.output);
        if(isSweep){
            status.setText(String(stopped?"IMD sweep cancelled ":partial?(r.code==0?"IMD sweep running ":"IMD sweep interrupted "):"IMD sweep complete ")+String(completed)+"/"+String(count)+" | "+String(good)+" measured, "+String(skipped)+" skipped",dontSendNotification);
            if(r.code!=0)diagnostic("IMD PARTIAL FAILURE",r.output);
        }else status.setText("IMD complete | "+field(r.output,"imd_excluded")+" ambiguous/out-of-band products excluded",dontSendNotification);
        log.setText("IMD ratios relative to RSS of output carriers. Sweep cards and spectrum refer to first valid pair; graph and CSV contain all measured pairs. Display floor -200 dB is not a claim of zero distortion. Skipped codes: 1 unresolved FFT bins, 2 silent carriers, 3 no unambiguous products, 4 invalid tone ordering or Nyquist. "+field(r.output,"imd_error"),false);
        repaint();
    }
    void handleExtendedDynamics(Result r){
        if(r.code!=0||field(r.output,"dynamic_capture_end")!="1"){clearResult();status.setText("Continuous dynamics failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        try{
            opa::DynamicCapture s;auto v=[&](const String& key){auto x=field(r.output,key).getDoubleValue();if(!std::isfinite(x))throw std::runtime_error("Non-finite dynamics metadata");return x;};
            s.rate=v("sample_rate");s.hz=v("frequency_hz");s.low=v("dynamic_low");s.high=v("dynamic_high");s.settle=v("dynamic_settle_s");s.up=v("dynamic_up_s");s.down=v("dynamic_down_s");s.channel=static_cast<int>(v("dynamic_channel"));s.ramp=v("dynamic_ramp")!=0;s.latency=static_cast<std::size_t>(v("latency_samples"));s.attack=v("attack_ms");s.release=v("release_ms");s.base=v("baseline_gain_db");s.held=v("high_gain_db");s.recovered=v("recovered_gain_db");
            s.fit.valid=v("compressor_fit_valid")!=0;if(s.fit.valid){s.fit.threshold=v("compressor_threshold_dbfs");s.fit.ratio=v("compressor_ratio");s.fit.knee=v("compressor_knee_db");s.fit.error=v("compressor_fit_rmse_db");}
            int count=static_cast<int>(v("dynamic_count"));if(count<3||count>80000||s.hz<=0||s.low>=s.high||s.channel<0||s.channel>4||s.settle<=0||s.up<=0||s.down<=0)throw std::runtime_error("Invalid dynamics grid");
            s.points.reserve(count);for(auto& line:StringArray::fromLines(r.output))if(line.startsWith("dynamic_sample=")){
                auto row=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");if(row.size()!=5||s.points.size()>=static_cast<std::size_t>(count))throw std::runtime_error("Invalid dynamics row");
                opa::DynamicSample q{row[0].getDoubleValue(),row[2].getDoubleValue(),row[3].getDoubleValue(),row[4].getDoubleValue(),row[1].getIntValue()};
                if(!std::isfinite(q.ms)||!std::isfinite(q.input)||!std::isfinite(q.output)||!std::isfinite(q.gain)||q.segment<0||q.segment>2||(!s.points.empty()&&(q.ms<=s.points.back().ms||q.segment<s.points.back().segment)))throw std::runtime_error("Invalid dynamics sample");s.points.push_back(q);
            }
            if(s.points.size()!=static_cast<std::size_t>(count))throw std::runtime_error("Incomplete dynamics data");
            latency=String(static_cast<int>(s.latency))+" samples";frequency=formatHz(s.hz);gain=s.ramp?"N/A":String(s.held,2)+" dB";thd=s.ramp||s.attack<0?"N/A":String(s.attack,2)+" ms";thdn=s.ramp||s.release<0?"N/A":String(s.release,2)+" ms";
            measurementMeta["analysis"]=s.ramp?"Continuous dynamics ramp":"Configurable dynamics step";measurementMeta["dynamics_channel"]=opa::ScopeView::channelName(s.channel);measurementMeta.erase("requested_peak_dbfs");
            dynamicPlot.setData(std::move(s));dynamicPlot.setView(dynamicView.getSelectedId()-1);valid=true;recordResult(r.output);
            status.setText("Continuous dynamics complete | "+String(count)+" cycles",dontSendNotification);
            log.setText("Per-cycle fundamental gain, reported latency removed. Ramp fit estimates an equivalent soft-knee compressor only when branches agree and fit error is small; not plugin knob values. Attack/release are observed 63.2% crossings, dependent on selected levels and durations. CSV retains every cycle.",false);repaint();
        }catch(const std::exception& ex){clearResult();status.setText("Continuous dynamics invalid: "+String(ex.what()),dontSendNotification);diagnostic("DYNAMICS INVALID",String(ex.what()));}
    }
    void handleDynamics(Result r){
        if(extendedDynamics()){handleExtendedDynamics(std::move(r));return;}
        if(r.code!=0||field(r.output,"dynamics_end")!="1"){
            clearResult();log.setText(r.output,false);status.setText("Dynamics failed (status "+String(r.code)+")",dontSendNotification);return;
        }
        tonePlot.load(r.output);valid=tonePlot.hasData();if(valid)recordResult(r.output);
        auto a=field(r.output,"attack_ms").getDoubleValue(),b=field(r.output,"release_ms").getDoubleValue();
        gain=String(field(r.output,"high_gain_db").getDoubleValue(),2)+" dB";
        thd=a<0?"N/A":String(a,2)+" ms";thdn=b<0?"N/A":String(b,2)+" ms";
        latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"frequency_hz").getDoubleValue());
        log.setText("Attack/release = first 63.2% crossing of observed dB gain change. One-cycle resolution; N/A if no measurable change. Static curve uses independent levels; times are estimates, not plugin knob values.",false);
        status.setText("Dynamics measurement complete",dontSendNotification);repaint();
    }
    void showFrequencySweep(){
        int metric=sweepMetric.getSelectedId()-1;if(metric<0||metric>=22)return;
        String title=sweepMetric.getText()+(metric==2?" (dB)": " (dB relative to fundamental)");
        plot.setMode(0);plot.setFrequencyMetric(title,metric==2?-24.:-static_cast<double>(sweepFloor.getSelectedId()));
        if(measuredSweepBasis==0)plot.setData(frequencyCurves[0][metric]);
        else {int first=measuredSweepBasis==1?1:3;plot.setComparison(first==1?"Left":"Mid",frequencyCurves[first][metric],true,first==1?"Right":"Side",frequencyCurves[first+1][metric],true);}
    }
    void handleFrequencySweep(Result r){
        for(auto& channel:frequencyCurves)for(auto& points:channel)points.clear();
        if(r.code!=0||field(r.output,"frequency_sweep_end")!="1"){clearResult();status.setText("Frequency sweep failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        measuredSweepBasis=field(r.output,"frequency_sweep_basis").getIntValue();
        auto db=[](double ratio){return 20*std::log10(std::max(1e-15,ratio));};
        const double missing=std::numeric_limits<double>::quiet_NaN();
        for(auto& line:StringArray::fromLines(r.output)){
            auto key=line.upToFirstOccurrenceOf("=",false,false);
            if(key!="frequency_sweep"&&key!="frequency_harmonic")continue;
            auto parts=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
            if(parts.size()!=(key=="frequency_sweep"?8:7))continue;
            int ch=parts[0].getIntValue();if(ch<0||ch>4)continue;
            auto v=[&](int i){return parts[i].getDoubleValue();};
            auto add=[&](int metric,double value){frequencyCurves[ch][metric].push_back({v(1),value,0,0});};
            if(key=="frequency_sweep"){add(0,v(5)>0?db(v(3)):missing);add(1,v(6)>0?db(v(4)):missing);add(2,v(2));}
            else {int order=parts[2].getIntValue();if(order>=2&&order<=20)add(order+1,v(6)>0?v(5):missing);}
        }
        int first=measuredSweepBasis==0?0:measuredSweepBasis==1?1:3;
        auto count=field(r.output,"frequency_sweep_points").getIntValue();
        if(count<2||static_cast<int>(frequencyCurves[first][0].size())!=count||(measuredSweepBasis&&static_cast<int>(frequencyCurves[first+1][0].size())!=count)){clearResult();status.setText("Incomplete frequency sweep",dontSendNotification);return;}
        valid=true;latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
        plot.setDomain(frequencyCurves[first][0].front().hz,frequencyCurves[first][0].back().hz);
        measurementMeta["frequency_sweep_basis"]=sweepBasis.getText().toStdString();
        recordResult(r.output);showFrequencySweep();
        status.setText("1D sweep complete | "+String(count)+" frequencies per channel",dontSendNotification);
        diagnostic("FREQUENCY SWEEP",status.getText()+" | "+sweepBasis.getText());
        log.setText("Coherent stepped tones, ten cycles minimum. THD is unavailable above the last in-band harmonic. Missing fundamental invalidates relative distortion; CSV has validity flags.",false);repaint();
    }
    void updateSpectrogramDisplay(){
        spectrogramPlot.setDisplay(-sweepFloor.getSelectedId(),spectrogramTop.getSelectedId()-101,spectrogramAxis.getSelectedId()==2);
    }
    void handleSpectrogram(Result r){
        if(r.code!=0){clearResult();log.setText(r.output.substring(0,4096),false);status.setText("2D sweep failed - see Logs",dontSendNotification);return;}
        try{
            auto s=opa::parseSpectrogram(r.output.toStdString());
            auto description=String(static_cast<int>(s.frames))+" frames x "+String(static_cast<int>(s.bins()))+" bins | "+String(s.rate/s.fftSize,2)+" Hz/bin";
            measurementMeta["spectrogram_channel"]=opa::SpectrogramView::channelName(s.channel).toStdString();
            measurementMeta["spectrogram_fft_size"]=std::to_string(s.fftSize);measurementMeta["spectrogram_hop_samples"]=std::to_string(s.hop);
            measurementMeta["spectrogram_start_hz"]=std::to_string(s.start);measurementMeta["spectrogram_stop_hz"]=std::to_string(s.stop);
            measurementMeta["spectrogram_duration_s"]=std::to_string(s.duration);measurementMeta["spectrogram_curve"]=s.exponential?"exponential":"linear";
            measurementMeta["spectrogram_peak_dbfs"]=std::to_string(s.peakDb);measurementMeta["spectrogram_window"]="periodic Hann, coherent gain corrected";
            latency=String(static_cast<int>(s.latency))+" samples";frequency=formatHz(s.rate);
            spectrogramPlot.setData(std::move(s));updateSpectrogramDisplay();
            valid=true;recordResult("spectrogram_version=1\nspectrogram_end=1\n");exportCsv.setEnabled(true);spectrogramPng.setEnabled(true);
            status.setText("2D sweep complete | "+description,dontSendNotification);diagnostic("SPECTROGRAM RESULT",description);
            log.setText("Measured Hann STFT of output chirp, aligned by reported latency. Absolute peak dBFS per FFT bin; fast chirps spread energy across bins. CSV retains every cell. PNG is the native time x linear-frequency grid.",false);repaint();
        }catch(const std::exception& e){clearResult();status.setText("2D sweep invalid: "+String(e.what()),dontSendNotification);diagnostic("SPECTROGRAM INVALID",String(e.what()));}
    }
    void updateDistortionMapDisplay(){
        auto metric=sweepMetric.getSelectedId()-1;
        auto floor=metric==2?-std::min(40,sweepFloor.getSelectedId()):-sweepFloor.getSelectedId();
        distortionMapPlot.setDisplay(metric,sweepMetric.getText(),floor,spectrogramTop.getSelectedId()-101);
    }
    void handleDistortionMap(Result r){
        if(r.code!=0){clearResult();log.setText(r.output.substring(0,4096),false);status.setText("Distortion map failed - see Logs",dontSendNotification);return;}
        try{
            distortionMapPlot.load(r.output);updateDistortionMapDisplay();
            measurementMeta["distortion_map_channel"]=spectrogramChannel.getText().toStdString();
            measurementMeta["analysis"]="Frequency x input-level distortion map";measurementMeta.erase("requested_peak_dbfs");measurementMeta.erase("requested_tone_hz");
            latency=field(r.output,"latency_samples")+" samples";frequency=formatHz(field(r.output,"sample_rate").getDoubleValue());
            valid=true;recordResult(r.output);
            auto desc=field(r.output,"distortion_map_columns")+" frequencies x "+field(r.output,"distortion_map_rows")+" levels | "+String(static_cast<int>(distortionMapPlot.count()))+" cells";
            status.setText("Distortion map complete | "+desc,dontSendNotification);diagnostic("DISTORTION MAP RESULT",desc);
            log.setText("Independent coherent tones. THD includes all in-band harmonics; gray means unavailable, not zero. H2-H20 use dBc relative to the fundamental. CSV retains absolute harmonic levels and validity flags.",false);repaint();
        }catch(const std::exception& e){clearResult();status.setText("Distortion map invalid: "+String(e.what()),dontSendNotification);diagnostic("DISTORTION MAP INVALID",String(e.what()));}
    }
    void handleSweep(Result r){
        if(distortionMapSelected()){handleDistortionMap(std::move(r));return;}
        if(spectrogramSelected()){handleSpectrogram(std::move(r));return;}
        if(frequencySweepSelected()){handleFrequencySweep(std::move(r));return;}
        clearResult();
        if(r.code!=0||field(r.output,"sweep_end")!="1"){log.setText(r.output,false);status.setText("Sweep failed - see Logs",dontSendNotification);return;}
        tonePlot.load(r.output);tonePlot.setMode(4);
        auto n=tonePlot.sweepCount();
        auto expected=hardwareMode()?10:13;if(n!=expected){diagnostic("SWEEP INVALID","Expected "+String(expected)+" points; decoded "+String(n)+"\n"+r.output);status.setText("Sweep incomplete: "+String(n)+" / "+String(expected)+" points",dontSendNotification);return;}
        valid=true;frequency=formatHz(toneFrequency.getSelectedId());recordResult(r.output);
        diagnostic("SWEEP RESULT","Requested tone="+frequency+" | points="+String(n)+"\n"+r.output);
        log.setText("THD and THD+N at "+String(expected)+" input levels. Display floor -200 dB; CSV contains numerical values.",false);
        status.setText("Distortion sweep complete | "+frequency+" | "+String(expected)+" points",dontSendNotification);repaint();
    }
    void handleScope(Result r){
        if(r.code!=0||field(r.output,"scope_end")!="1"){clearResult();status.setText("Scope capture failed - see Logs",dontSendNotification);log.setText(r.output.substring(0,4096),false);return;}
        try{
            opa::ScopeCapture s;s.rate=field(r.output,"sample_rate").getDoubleValue();s.hz=field(r.output,"frequency_hz").getDoubleValue();s.latency=static_cast<std::size_t>(field(r.output,"latency_samples").getLargeIntValue());s.shape=field(r.output,"scope_shape").getIntValue();s.cycles=field(r.output,"scope_cycles").getIntValue();s.channel=field(r.output,"scope_channel").getIntValue();s.peak=field(r.output,"scope_peak").getDoubleValue();s.period=static_cast<std::size_t>(field(r.output,"scope_period_samples").getLargeIntValue());
            auto count=field(r.output,"scope_samples").getLargeIntValue();
            if(count<3||count>131072||!std::isfinite(s.rate)||s.rate<8000||s.rate>384000||!std::isfinite(s.hz)||s.hz<=0||s.hz>=s.rate/2||s.cycles<1||s.cycles>8||s.period<3||s.period>131072||static_cast<std::size_t>(count)!=s.period*s.cycles||s.shape<0||s.shape>3||s.channel<0||s.channel>4)throw std::runtime_error("Invalid scope metadata");
            s.input.reserve(static_cast<std::size_t>(count));s.output.reserve(static_cast<std::size_t>(count));
            for(auto& line:StringArray::fromLines(r.output))if(line.startsWith("scope_sample=")){
                auto row=StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
                if(row.size()!=4||row[0].getLargeIntValue()!=static_cast<int64>(s.input.size())||s.input.size()>=static_cast<std::size_t>(count))throw std::runtime_error("Invalid scope sample index");
                auto x=row[2].getDoubleValue(),y=row[3].getDoubleValue();if(!std::isfinite(x)||!std::isfinite(y))throw std::runtime_error("Invalid scope amplitude");s.input.push_back(x);s.output.push_back(y);
            }
            if(s.input.size()!=static_cast<std::size_t>(count))throw std::runtime_error("Incomplete scope data");
            auto maxShift=std::min(2048,static_cast<int>(count)-2);scopeDelay.setRange(-maxShift,maxShift,1);scopeDelay.setValue(0,dontSendNotification);
            latency=String(static_cast<int>(s.latency))+" samples";frequency=formatHz(s.hz);gain=thd=thdn="N/A";
            measurementMeta["analysis"]="Scope waveform / transfer";measurementMeta["scope_shape"]=opa::ScopeView::shapeName(s.shape);measurementMeta["scope_channel"]=opa::ScopeView::channelName(s.channel);measurementMeta["scope_export_alignment"]="reported latency compensated; display shift not applied";
            scopePlot.setData(std::move(s));updateScopeDisplay();valid=true;recordResult(r.output);
            status.setText("Scope complete | "+String(count)+" samples | "+frequency,dontSendNotification);
            log.setText("Band-limited periodic stimulus (up to 128 Fourier terms). Output aligned by reported latency; manual shift is display only. XY loops can also result from ordinary phase response or delay, not necessarily hysteresis. CSV exports every aligned sample.",false);repaint();
        }catch(const std::exception& ex){clearResult();status.setText("Scope invalid: "+String(ex.what()),dontSendNotification);diagnostic("SCOPE INVALID",String(ex.what()));}
    }
    void handleMeasurement(Result r) {
        if(extendedScope()){handleScope(std::move(r));return;}
        log.setText(r.code==0?"Measured spectrum and waveform. THD+N excludes DC and fundamental; residual includes noise and non-harmonic spurs.":r.output,false);
        auto g=field(r.output,"gain_db"),t=field(r.output,"thd_ratio"),l=field(r.output,"latency_samples"),f=field(r.output,"frequency_hz");
        if(r.code!=0||g.isEmpty()||t.isEmpty()||l.isEmpty()||f.isEmpty()||field(r.output,"tone_end")!="1"){
            clearResult();status.setText("Measurement failed (status "+String(r.code)+")",dontSendNotification);return;
        }
        gain=String(g.getDoubleValue(),3)+" dB";
        thd=String(t.getDoubleValue()*100,6)+" %";
        thdn=String(field(r.output,"thdn_ratio").getDoubleValue()*100,6)+" %";
        tonePlot.load(r.output);
        latency=l+" samples";frequency=formatHz(f.getDoubleValue());valid=true;recordResult(r.output);
        if(field(r.output,"alias_end")=="1"){
            auto ratio=field(r.output,"alias_ratio").getDoubleValue();
            auto ambiguous=field(r.output,"alias_ambiguous");
            thd=String(ratio*100,6)+" %";tonePlot.setMode(8);
            log.setText("Folded orders 2-20: candidate energy relative to fundamental. "+ambiguous+" ambiguous orders excluded. Labels show folded kHz. Not a pure alias/noise separation.",false);
        }
        if(field(r.output,"alias_end")=="1"&&tonePlot.aliasCount()==0){thd="N/A";status.setText("No eligible folded orders at "+frequency+" - increase tone frequency",dontSendNotification);}
        else status.setText(editorFailure.isEmpty()?"Measurement complete":"Measured without editor - "+editorFailure,dontSendNotification);repaint();
    }
    void cancelMeasurement(){
        if(hardwareDeep&&busy&&hardwareWindow){if(hardwareWindow->view().isRunning())hardwareWindow->view().cancel();else hardwareDeepFailed("cancelled");return;}
        if(hardwareMode()&&hardwareWindow&&hardwareWindow->view().isRunning()){hardwareWindow->view().cancel();return;}
        if(liveChain&&chainEditorReady()){closeSession();return;}
        if(offlineImdDir!=File{}&&offlineImdFinalAt==0&&softCancelAt==0){
            if(offlineImdDir.getChildFile("stop-measurement").replaceWithText("stop\n")){softCancelAt=Time::getMillisecondCounterHiRes();status.setText("Stopping IMD after current processing batch...",dontSendNotification);cancelWork.setButtonText("Force stop");return;}
        }
        if(sessionRunning&&sessionPending&&sessionMode==9&&imdRun.getSelectedId()!=1&&softCancelAt==0){
            if(sessionDir.getChildFile("stop-measurement").replaceWithText("stop\n")){
                softCancelAt=Time::getMillisecondCounterHiRes();status.setText("Stopping IMD after current processing batch...",dontSendNotification);cancelWork.setButtonText("Force stop");return;
            }
        }
        cancelActive("Cancelled by user");
    }
    void cancelActive(String reason){
        if(!busy||cancelRequested||workerCancel==File{})return;
        if(!workerCancel.replaceWithText("cancel\n")){status.setText("Cannot signal worker cancellation - see Logs",dontSendNotification);return;}
        cancelRequested=true;cancelReason=reason;autoRefresh.setToggleState(false,dontSendNotification);queuedAddChain=-1;measureAfterStageSave=false;queuedPath.clear();
        diagnostic("WORKER CANCEL",reason+" | "+currentPath);
        status.setText(reason+" - stopping isolated worker",dontSendNotification);cancelWork.setEnabled(false);
    }
    bool analyzerForeground()const{
#if JUCE_WINDOWS
        auto* top=getTopLevelComponent();auto hwnd=top?static_cast<HWND>(top->getWindowHandle()):nullptr;
        return hwnd&&GetForegroundWindow()==hwnd&&!IsIconic(hwnd);
#else
        return false;
#endif
    }
    void restoreLostForeground(bool wasForeground){
#if JUCE_WINDOWS
        // Never take focus away from a different active application or restore a minimized window.
        if(!wasForeground||GetForegroundWindow()!=nullptr)return;
        auto* top=getTopLevelComponent();auto hwnd=top?static_cast<HWND>(top->getWindowHandle()):nullptr;
        if(hwnd&&IsWindowVisible(hwnd)&&!IsIconic(hwnd)){
            auto ok=SetForegroundWindow(hwnd);
            diagnostic("UI FOREGROUND RECOVERY",String(ok?"accepted":"declined by Windows"));
        }
#else
        (void)wasForeground;
#endif
    }
    void launch(String label,StringArray args,int timeout,std::function<void(Result)> done) {
        if(busy)return;
        if(worker.joinable())worker.join();
        if(stateDirectory.createDirectory().failed()){status.setText("Cannot create worker control directory",dontSendNotification);if(sessionRunning){sessionRunning=false;sessionReady=false;sessionPending=false;sessionClosing=false;stageEditing=false;liveChain=false;}setBusy(false);return;}
        workerStartedAt=Time::getMillisecondCounterHiRes();softCancelAt=0;
        deepWorkerDeadlineMinutes=0;deepElapsedSeconds=-1;
        workerCancel=stateDirectory.getChildFile(Uuid().toString()+".cancel");cancelRequested=false;cancelReason.clear();closeRequestedAt=0;
        auto cancelFile=workerCancel;args.insert(2,"--cancel-file");args.insert(3,cancelFile.getFullPathName());
        setBusy(true);status.setText(label,dontSendNotification);log.clear();
        diagnostic("WORKER START",label+" | "+currentPath+" | type="+types.getText()+" | timeout_ms="+String(timeout)+"\n"+args.joinIntoString("\n"));
        Component::SafePointer<MainView> safe(this);
        bool wasForeground=analyzerForeground();
        worker=std::thread([safe,args=std::move(args),timeout,label,done=std::move(done),cancelFile,wasForeground]()mutable{
            auto r=runWorker(args,timeout);
            MessageManager::callAsync([safe,r=std::move(r),label,done=std::move(done),cancelFile,wasForeground]()mutable{
                cancelFile.deleteFile();
                if(auto* self=safe.getComponent()){
                    self->diagnosticResult(label,r);auto cancelled=self->cancelRequested||r.code==130;auto reason=self->cancelReason;
                    self->busy=false;self->cancelRequested=false;self->softCancelAt=0;self->workerCancel=File{};
                    auto stoppedDeep=self->deepWorkerDeadlineMinutes>0?self->deepProgressFolder:File{};
                    if(self->deepWorkerDeadlineMinutes>0){self->stopTimer();self->showDeepProgress(false);self->deepProgressFolder=File{};}
                    self->deepWorkerDeadlineMinutes=0;self->deepElapsedSeconds=-1;
                    if(self->offlineImdDir!=File{}){self->finishOfflineImd(std::move(r),cancelled,reason);self->restoreLostForeground(wasForeground);return;}
                    // Session callbacks must clean up their mailbox/state; other cancelled operations must not chain new work.
                    if(!cancelled||self->sessionRunning){if(cancelled)r.code=130;done(std::move(r));}
                    else {self->nullRendering=false;self->clearResult();}
                    if(cancelled&&!self->busy){
                        bool partial=self->analysis.getSelectedId()==9&&self->valid&&self->measurementMeta.contains("imd_completion")&&self->measurementMeta.at("imd_completion")=="partial";
                        if(!partial)self->clearResult();
                        self->status.setText((reason.isEmpty()?String("Cancelled"):reason)+(stoppedDeep!=File{}?(stoppedDeep.getChildFile("matrix-plan.csv").existsAsFile()?" - completed conditions retained; use Resume on matrix":" - completed settings retained; use Resume"):partial?" - completed sweep points retained":" - worker stopped; controls restored"),dontSendNotification);
                    }
                    if(cancelled&&stoppedDeep.isDirectory()&&!self->workflowTest)stoppedDeep.revealToUser();
                    self->diagnostic("STATUS",self->status.getText());self->setBusy(self->busy);if(!self->busy)self->restoreLostForeground(wasForeground);
                }
            });
        });
    }
    bool clap()const{return currentPath.endsWithIgnoreCase(".clap");}
    String tool()const{return clap()?"opa_clap_probe":"opa_probe";}
    void scanTypes() {
        if(currentPath.isEmpty()||busy)return;
        types.clear(dontSendNotification);clearParams();clearResult();editorFailure.clear();
        launch("Inspecting plugin in worker...",supervised(tool(),{"--scan",currentPath},30000),35000,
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
                refreshLayout();
                if(types.getNumItems()==1){if(chainsOpen)status.setText("Plugin selected - choose A or B and Add selected",dontSendNotification);else editSelected();}
                else if(types.getNumItems()>1){status.setText(chainsOpen?"Choose a plugin type, then Add selected":"Choose a plugin type, then Open plugin UI",dontSendNotification);}
                else{auto lines=StringArray::fromLines(r.output);lines.removeEmptyStrings();
                    status.setText("Could not load plugin: "+(lines.isEmpty()?"status "+String(r.code):lines[lines.size()-1].substring(0,200)),dontSendNotification);}

            });
    }
    int getNumRows() override{return paths.size();}
    void paintListBoxItem(int row,Graphics& g,int w,int h,bool selected)override{
        if(row<0||row>=paths.size())return;
        if(selected)g.fillAll(Colour(0xff2c4948));
        g.setColour(ink);g.setFont(14.0f);
        auto p=File(paths[row]);
        g.drawFittedText(p.getFileNameWithoutExtension(),8,2,w-60,h-4,Justification::centredLeft,1);
        g.setColour(muted);g.setFont(11.0f);g.drawText(p.hasFileExtension("clap")?"CLAP":"VST3",w-48,2,42,h-4,Justification::centredRight);
    }
    void activatePath(const String& path){
        currentPath=path;types.clear(dontSendNotification);clearParams();clearResult();editorFailure.clear();
        details.setText(File(currentPath).getFileNameWithoutExtension()+"  |  "+(clap()?"CLAP":"VST3"),dontSendNotification);
        details.setTooltip(currentPath);refreshLayout();setBusy(busy);scanTypes();
    }
    void selectedRowsChanged(int row)override{
        if(hardwareMode()||filtering||row<0||row>=paths.size())return;
        uiTrace("LIBRARY SELECTION","row="+String(row));
        auto path=paths[row];if(path==currentPath)return;
        if(sessionRunning){queuedPath=path;closeSession();return;}
        if(!busy)activatePath(path);
    }
    void listBoxItemDoubleClicked(int row,const MouseEvent&)override{
        if(hardwareMode()||row<0||row>=paths.size())return;
        if(sessionReady&&paths[row]==currentPath){editSelected();return;}
        if(busy)return;
        if(paths[row]==currentPath&&types.getSelectedId()>0)editSelected();
        else if(paths[row]==currentPath)scanTypes();
        else activatePath(paths[row]);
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
        addChildComponent(deepProgressBar);addChildComponent(deepProgressLabel);
        deepProgressLabel.setColour(Label::textColourId,ink);
        for(auto* c:std::initializer_list<Component*>{&title,&sub,&heading,&status,&details,&discover,&browse,&reference,&measure,&inspect,&list,&types,&log,&analysis,&rate,&block,&fftSize,&level,&linearMethod,&phaseView,&sweepKind,&sweepMetric,&sweepDensity,&sweepBasis,&sweepFloor,&sweepStart,&sweepStop,&spectrogramCurve,&spectrogramDuration,&spectrogramFft,&spectrogramOverlap,&spectrogramChannel,&spectrogramAxis,&spectrogramTop,&spectrogramPng,&spectrogramReset,&spectrogramPlot,&distortionMapPlot,&mapDensity,&mapLow,&mapHigh,&mapStep,&stereoPath,&stereoMethod,&stereoFirst,&stereoSecond,&stereoOpacity,&stereoOpacityLabel,&hold,&clearHold,&zoom,&plot,&tonePlot,&toneFrequency,&toneView,&scopeShape,&scopeCycles,&scopeChannel,&scopeDelay,&scopeInput,&scopeOutput,&scopeReset,&scopePlot,&dynamicsView,&stepHigh,&stepDuration,&dynamicsRun,&dynamicView,&dynamicLow,&dynamicHigh,&dynamicSettle,&dynamicUp,&dynamicDown,&dynamicChannel,&dynamicPlot,&noiseMode,&noiseAverages,&noiseChannel,&noiseSettle,&noiseView,&noiseFloor,&noiseFft,&noisePlot,&reverbDuration,&reverbSettle,&reverbChannel,&reverbView,&reverbBand,&reverbFloor,&reverbRaw,&reverbZoom,&reverbExcitation,&reverbPath,&reverbWav,&irNormalize,&irTrim,&irLatency,&reverbPlot,&editPlugin,&resetSettings,&paramChoice,&paramValue,&applyParam,&closeEditor,&autoRefresh,&genericParams,&exportCsv,&savePreset,&loadPreset,&driveMeters,&sourceLabel,&search,&linearTab,&harmonicTab,&scopeTab,&dynamicsTab,&aliasTab,&sweepTab,&hammerTab,&perfTab,&nullTab,&imdTab,&stereoTab,&noiseTab,&reverbTab,&advanced,&openLogs,&chainsButton,&chainChoice,&stageChoice,&chainSummary,&addStage,&bypassStage,&removeStage,&compareChains,&editStage,&moveStageUp,&moveStageDown,&saveChains,&loadChains,&liveChainButton,&nullSignal,&nullDuration,&nullChannels,&nullBasis,&nullAlign,&nullMatch,&nullRepeat,&nullImport,&nullExport,&hardwareNullReset,&showMeasureEditors,&imdPreset,&imdRun,&imdView,&imdLow,&imdHigh,&imdRatio,&imdLowLabel,&imdHighLabel,&imdRatioLabel,&imdStrategy,&imdResolution,&imdStep,&imdStart,&imdStop,&imdSpacing,&imdStartLabel,&imdStopLabel,&imdSpacingLabel,&imdPairFloor,&imdPairTop,&imdPairPlot,&hardwareButton,&hardwareTarget,&hardwareArm,&hardwareRaw,&validationButton,&deepButton,&resumeButton,&replicaButton,&datasetButton,&cancelWork})addAndMakeVisible(c);
        addAndMakeVisible(uiPulse);uiPulse.setColour(Label::textColourId,muted);uiPulse.setJustificationType(Justification::centredRight);uiPulse.setInterceptsMouseClicks(false,false);
        uiPulse.setTooltip("Interface heartbeat. If this stops changing while the log continues, the screen is not repainting.");
        title.setText("OpenPluginAnalyzer",dontSendNotification);title.setFont(22.0f);title.setColour(Label::textColourId,ink);
        sub.setText(OPA_APP_VERSION "  /  AUDIO PLUGIN ANALYSIS",dontSendNotification);sub.setColour(Label::textColourId,muted);
        heading.setText("PLUGIN LIBRARY (0)",dontSendNotification);heading.setColour(Label::textColourId,accent);
        details.setText("Choose a plugin from the library",dontSendNotification);details.setColour(Label::textColourId,ink);details.setFont(16.f);
        sourceLabel.setColour(Label::textColourId,muted);sourceLabel.setFont(12.f);setSource("No measurement yet");
        search.setTextToShowWhenEmpty("Search plugins...",muted);search.onTextChange=[this]{rebuildLibrary();};
        for(auto* tab:{&linearTab,&harmonicTab,&scopeTab,&dynamicsTab,&aliasTab,&sweepTab,&hammerTab,&perfTab,&nullTab,&imdTab,&stereoTab,&noiseTab,&reverbTab})tab->setColour(TextButton::buttonOnColourId,Colour(0xff2c6960));
        linearTab.onClick=[this]{selectTab(2);};harmonicTab.onClick=[this]{selectTab(1);};scopeTab.onClick=[this]{selectTab(1,true);};
        dynamicsTab.onClick=[this]{selectTab(4);};aliasTab.onClick=[this]{selectTab(5);};sweepTab.onClick=[this]{selectTab(3);};hammerTab.onClick=[this]{selectTab(6);};perfTab.onClick=[this]{selectTab(7);};nullTab.onClick=[this]{selectTab(8);};imdTab.onClick=[this]{selectTab(9);};stereoTab.onClick=[this]{selectTab(10);};noiseTab.onClick=[this]{selectTab(11);};reverbTab.onClick=[this]{selectTab(12);};
        imdPreset.addItem("SMPTE tones (60 / 7k)",1);imdPreset.addItem("DIN tones (250 / 8k)",2);imdPreset.addItem("CCIF tones (19 / 20k)",3);imdPreset.addItem("Custom two-tone",4);imdPreset.setSelectedId(1,dontSendNotification);
        imdLow.setText("60",false);imdHigh.setText("7000",false);imdRatio.setText("4",false);
        for(auto* e:{&imdLow,&imdHigh,&imdRatio}){e->setInputRestrictions(12,"0123456789.");e->setSelectAllWhenFocused(true);e->onTextChange=[this]{imdPreset.setSelectedId(4,dontSendNotification);clearResult();};}
        imdLowLabel.setText("Low (Hz)",dontSendNotification);imdHighLabel.setText("High (Hz)",dontSendNotification);imdRatioLabel.setText("Low/high",dontSendNotification);
        for(auto* l:{&imdLowLabel,&imdHighLabel,&imdRatioLabel})l->setColour(Label::textColourId,muted);
        imdLow.setTooltip("Low frequency in Hz");imdHigh.setTooltip("High frequency in Hz");imdRatio.setTooltip("Low/high linear amplitude ratio");
        imdPreset.onChange=[this]{auto id=imdPreset.getSelectedId();if(id==1){imdLow.setText("60");imdHigh.setText("7000");imdRatio.setText("4");}else if(id==2){imdLow.setText("250",false);imdHigh.setText("8000",false);imdRatio.setText("4",false);}else if(id==3){imdLow.setText("19000",false);imdHigh.setText("20000",false);imdRatio.setText("1",false);}clearResult();};
        imdRun.addItem("Single pair",1);imdRun.addItem("Level sweep",2);imdRun.addItem("Frequency sweep",3);imdRun.addItem("Frequency x level map",4);imdRun.addItem("Frequency x frequency map",5);imdRun.setSelectedId(1,dontSendNotification);imdRun.onChange=[this]{clearResult();refreshLayout();setBusy(busy);status.setText("Click Measure to run this analysis",dontSendNotification);};
        imdStrategy.addItem("Original preset span",1);imdStrategy.addItem("Proportional (high axis)",2);imdStrategy.addItem("Fixed low / sweep high",3);imdStrategy.addItem("Fixed high / sweep low",4);imdStrategy.addItem("Nearby tones (low axis)",5);
        imdStrategy.setSelectedId(5,dontSendNotification);imdStrategy.onChange=[this]{clearResult();refreshLayout();setBusy(busy);};
        imdStrategy.setTooltip("Nearby: sweep the low tone and add the spacing to get the high tone. Original preset span retains +/- two octaves.");
        for(int n:{1,2,3,6,12})imdResolution.addItem("1/"+String(n)+" octave",n);
        imdResolution.setSelectedId(3,dontSendNotification);imdResolution.onChange=[this]{clearResult();};
        for(int n:{3,5,10,15,20,30,60})imdStep.addItem(String(n)+" dB step",n);
        imdStep.setSelectedId(5,dontSendNotification);imdStep.onChange=[this]{clearResult();};
        imdStart.setText("20",false);imdStop.setText("20000",false);imdSpacing.setText("10",false);
        for(auto* e:{&imdStart,&imdStop,&imdSpacing}){e->setInputRestrictions(12,"0123456789.");e->setSelectAllWhenFocused(true);e->onTextChange=[this]{clearResult();};}
        imdStartLabel.setText("Start Hz",dontSendNotification);imdStopLabel.setText("Stop Hz",dontSendNotification);imdSpacingLabel.setText("Gap Hz",dontSendNotification);
        for(auto* l:{&imdStartLabel,&imdStopLabel,&imdSpacingLabel})l->setColour(Label::textColourId,muted);
        imdSpacing.setTooltip("Nearby tone separation in Hz; choose an FFT large enough to resolve both tones");
        imdView.addItem("Spectrum",1);imdView.addItem("Products",2);imdView.addItem("Level sweep",3);imdView.addItem("Frequency sweep",4);imdView.addItem("Map: total",5);imdView.addItem("Map: second order",6);imdView.addItem("Map: third order",7);imdView.setSelectedId(2,dontSendNotification);imdView.onChange=[this]{updateView();};
        for(int v:{40,80,120,140,160,200,240})imdPairFloor.addItem("Floor -"+String(v)+" dB",v);imdPairFloor.setSelectedId(140,dontSendNotification);
        for(int v:{-60,-40,-20,0,12})imdPairTop.addItem("Top "+String(v)+" dB",v+101);imdPairTop.setSelectedId(101,dontSendNotification);imdPairFloor.onChange=imdPairTop.onChange=[this]{updatePairDisplay();};
        for(auto* t:{&nullAlign,&nullMatch,&nullRepeat})t->setColour(ToggleButton::textColourId,ink);
        nullAlign.setToggleState(true,dontSendNotification);
        nullAlign.onClick=[this]{if(nullResult&&!busy)showNullResult();};nullMatch.onClick=[this]{if(nullResult&&!busy)showNullResult();};
        nullChannels.addItem("Mono",1);nullChannels.addItem("Stereo",2);nullChannels.setSelectedId(1,dontSendNotification);
        for(int i=0;i<4;++i)nullBasis.addItem(i==0?"Left":i==1?"Right":i==2?"Mid":"Side",i+1);nullBasis.setSelectedId(1,dontSendNotification);
        nullChannels.onChange=[this]{clearResult();setBusy(busy);status.setText("Null channel mode changed - measure again",dontSendNotification);};
        nullBasis.onChange=[this]{if(nullResult&&!busy)showNullResult();};
        int ns=1;for(auto name:{"Sine","Log sweep","Multitone","White noise","Pink noise","Impulse","Imported WAV"})nullSignal.addItem(name,ns++);nullSignal.setSelectedId(3);
        for(int sec:{1,2,5,10})nullDuration.addItem(String(sec)+" s",sec);nullDuration.setSelectedId(2);
        nullImport.onClick=[this]{nullChooser=std::make_unique<FileChooser>("Choose mono or stereo WAV (same sample rate, max 10 s)",File{},"*.wav");nullChooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles,[safe=Component::SafePointer<MainView>(this)](const FileChooser& fc){if(auto* self=safe.getComponent();self&&fc.getResult().existsAsFile()){self->importedWav=fc.getResult();self->nullSignal.setSelectedId(7);self->status.setText("Selected "+self->importedWav.getFileName(),dontSendNotification);}});};
        nullExport.onClick=[this]{exportNullAudio();};hardwareNullReset.onClick=[this]{disarmHardware();clearResult();setBusy(busy);status.setText("Hardware A/B reset - arm to capture A",dontSendNotification);};
        chainChoice.addItem("Chain A",1);chainChoice.addItem("Chain B",2);chainChoice.setSelectedId(1,dontSendNotification);
        stageChoice.setTextWhenNothingSelected("No stages");chainSummary.setColour(Label::textColourId,muted);
        chainChoice.onChange=[this]{invalidateChainResult();refreshChain();setBusy(busy);};stageChoice.onChange=[this]{refreshChain();};
        cancelWork.onClick=[this]{cancelMeasurement();};cancelWork.setEnabled(false);cancelWork.setTooltip("Stops the isolated worker. Unsaved editor changes may be lost.");
        deepButton.setTooltip("Capture raw input/output WAVs for a saved state or a two-control grid; configure levels and stimuli. Close editors first.");deepButton.onClick=[this]{if(hardwareMode())startHardwareDeep();else startDeepCapture();};resumeButton.onClick=[this]{startDeepResume();};resumeButton.setTooltip("Resume an incomplete capture into a new sibling folder. Select the original resume-request.txt.");replicaButton.onClick=[this]{startReplicaValidation();};replicaButton.setTooltip("Replay a completed Deep Capture input into the selected replica plugin, using the saved sample rate and block size.");
        datasetButton.setTooltip("Inspect saved Deep Capture datasets without loading a plugin.");datasetButton.onClick=[this]{if(!datasetWindow)datasetWindow=std::make_unique<DeepInspectorWindow>();else datasetWindow->setVisible(true);datasetWindow->toFront(true);};
        validationButton.setTooltip("Run mathematical reference checks. Close any plugin editor before running.");
        validationButton.onClick=[this]{
            if(busy)return;
            launch("Running Validation Lab...",supervised("opa",{"--validate"},120000),125000,[this](Result r){
                auto total=field(r.output,"validation_total"),passed=field(r.output,"validation_passed");
                status.setText(field(r.output,"validation_end")=="1"?"Validation Lab: "+passed+" / "+total+" passed":"Validation Lab incomplete - see report",dontSendNotification);
                validationWindow=std::make_unique<ValidationWindow>(r);
            });
        };
        hardwareButton.onClick=[this]{showHardwareSettings();};hardwareTarget.onClick=[this]{changeHardwareTarget();};
        hardwareTarget.setTooltip("Use the audio interface instead of a plugin or chain");hardwareArm.onClick=[this]{if(hardwareArm.getToggleState()&&hardwareWindow&&!hardwareWindow->isVisible()&&hardwareWindow->view().canMeasure())hardwareArmedRoute=hardwareWindow->view().route();else disarmHardware();setBusy(busy);};
        hardwareRaw.onClick=[this]{if(hardwareWindow)hardwareWindow->view().saveRaw([safe=Component::SafePointer<MainView>(this)](String msg){if(auto* self=safe.getComponent())self->status.setText(msg,dontSendNotification);});};
        liveChainButton.onClick=[this]{openLiveChain();};
        chainsButton.onClick=[this]{if(liveChain){leaveLiveChain(ChainExit::hide);return;}chainsOpen=!chainsOpen;chainsButton.setToggleState(chainsOpen,dontSendNotification);refreshChain();refreshLayout();setBusy(busy);};
        addStage.onClick=[this]{addChainStage();};bypassStage.onClick=[this]{changeStage(false);};removeStage.onClick=[this]{changeStage(true);};
        compareChains.onClick=[this]{compareBoth();};editStage.onClick=[this]{editChainStage();};moveStageUp.onClick=[this]{reorderStage(-1);};moveStageDown.onClick=[this]{reorderStage(1);};saveChains.onClick=[this]{if(liveChain)leaveLiveChain(ChainExit::savePreset);else chooseChains(true);};loadChains.onClick=[this]{chooseChains(false);};
        nullRepeat.setTooltip("Repeatability only: ignores Chain B entirely");nullRepeat.onClick=[this]{invalidateChainResult();status.setText(nullRepeat.getToggleState()?"Repeatability mode - Chain B ignored":"A/B mode - measure again",dontSendNotification);};
        nullMatch.setTooltip("Optional: fits only a constant nonnegative gain. Raw and aligned results remain unscaled.");
        initDiagnostics();addMouseListener(this,true);openLogs.onClick=[this]{if(diagnosticFailed||!diagnosticFile.existsAsFile())status.setText("Diagnostic log unavailable: check application data folder permissions",dontSendNotification);else diagnosticFile.revealToUser();};
        openLogs.setTooltip("Open the local diagnostic log folder. Logs contain plugin paths and test settings.");
        advanced.onClick=[this]{advancedOpen=!advancedOpen;advanced.setToggleState(advancedOpen,dontSendNotification);refreshLayout();};
        status.setText("Discover plugins, then click a plugin to open its interface",dontSendNotification);status.setColour(Label::textColourId,accent);
        log.setMultiLine(true);log.setReadOnly(true);log.setScrollbarsShown(true);
        list.setRowHeight(24);types.setTextWhenNothingSelected("Choose plugin type");
        types.onChange=[this]{clearParams();clearResult();setBusy(busy);if(!busy&&types.getSelectedId()>0){if(chainsOpen)status.setText("Plugin type selected - choose A or B and Add selected",dontSendNotification);else editSelected();}};
        paramChoice.setTextWhenNothingSelected("CLAP parameter");
        paramValue.setTextToShowWhenEmpty("Native value",muted);
        paramChoice.onChange=[this]{
            auto i=paramChoice.getSelectedId()-1;
            if(i>=0&&i<static_cast<int>(parameters.size()))paramValue.setText(String(parameters[static_cast<std::size_t>(i)].value,10),false);
            setBusy(busy);
        };
        editPlugin.onClick=[this]{editSelected();};editPlugin.setColour(TextButton::buttonColourId,Colour(0xff2c6960));
        closeEditor.onClick=[this]{closeSession();};genericParams.onClick=[this]{readParams();};
        autoRefresh.setColour(ToggleButton::textColourId,ink);
        showMeasureEditors.setColour(ToggleButton::textColourId,ink);
        showMeasureEditors.setTooltip("Compatibility fallback: show temporary VST3 measurement editors on screen instead of parking them outside the visible Windows desktop (behind on Linux).");
        driveMeters.setColour(ToggleButton::textColourId,ink);
        driveMeters.onClick=[this]{
            auto flag=sessionDir.getChildFile("meter");
            if(driveMeters.getToggleState()){
                if(!flag.replaceWithText("on")){driveMeters.setToggleState(false,dontSendNotification);status.setText("Cannot enable meter signal",dontSendNotification);}
            }else flag.deleteFile();
        };
        exportCsv.onClick=[this]{exportMeasurement();};
        savePreset.onClick=[this]{choosePreset(true);};loadPreset.onClick=[this]{choosePreset(false);};
        applyParam.onClick=[this]{applySelectedParam();};
        resetSettings.onClick=[this]{
            auto key=pluginKey();auto it=savedStates.find(key);
            if(it!=savedStates.end()){it->second.deleteFile();savedStates.erase(it);}
            overrides.erase(key);failedLibraryStates.erase(key);clearParams();clearResult();status.setText("Plugin settings reset to defaults",dontSendNotification);
        };
        analysis.addItem("Harmonic analysis",1);analysis.addItem("Linear response",2);analysis.addItem("Distortion sweep",3);analysis.addItem("Dynamics",4);analysis.addItem("Aliasing",5);analysis.addItem("Hammerstein",6);analysis.addItem("Performance",7);analysis.addItem("Null test",8);analysis.addItem("IMD",9);analysis.addItem("Stereo",10);analysis.addItem("Noise",11);analysis.addItem("Reverb",12);analysis.setSelectedId(2);
        for(int v:{44100,48000,88200,96000,176400,192000})rate.addItem(formatHz(v),v);
        rate.setSelectedId(48000);
        for(int v:{64,128,256,512,1024,2048})block.addItem(String(v)+" samples",v);
        block.setSelectedId(512);
        for(int v:{16384,65536,262144,1048576})fftSize.addItem("FFT "+String(v),v);
        fftSize.setSelectedId(65536);
        for(int v:{-60,-36,-24,-18,-12,-6,0})level.addItem(String(v)+" dBFS",101+v);
        level.setSelectedId(83);
        linearMethod.addItem("Live broadband",3);linearMethod.addItem("Stepped sine",1);linearMethod.addItem("Impulse (fast)",2);linearMethod.setSelectedId(3,dontSendNotification);
        linearMethod.setTooltip("Live broadband measures many frequencies simultaneously. Stepped sine is detailed and manual. Impulse is for linear filters.");
        autoRefresh.setToggleState(false,dontSendNotification);
        autoRefresh.setTooltip("Off by default. Tick to repeat measurements of the open plugin in Live broadband, Impulse or Harmonic mode. Pauses while interacting with the analyzer; unavailable for stepped sine or saved chains.");
        linearMethod.onChange=[this]{clearResult();plot.clearHold();if(libraryEditorReady()){setBusy(busy);requestSession();}else status.setText("Method changed - click Measure",dontSendNotification);};
        phaseView.addItem("Magnitude",1);phaseView.addItem("Wrapped phase",2);phaseView.addItem("Unwrapped phase",3);phaseView.setSelectedId(1);
        phaseView.onChange=[this]{plot.setMode(phaseView.getSelectedId()-1);if(analysis.getSelectedId()==10)showStereoPath();};
        stereoPath.addItem("L/R responses",9);stereoPath.addItem("M/S responses",10);stereoPath.addItem("L/R crosstalk",11);stereoPath.addItem("M/S leakage",12);stereoPath.addSeparator();
        for(int id=0;id<8;++id)stereoPath.addItem(stereoName(id),id+1);
        stereoPath.setSelectedId(10,dontSendNotification);stereoPath.onChange=[this]{if(analysis.getSelectedId()==10){stereoFirst.setToggleState(true,dontSendNotification);stereoSecond.setToggleState(true,dontSendNotification);showStereoPath();}};
        stereoFirst.setToggleState(true,dontSendNotification);stereoSecond.setToggleState(true,dontSendNotification);
        stereoFirst.onClick=stereoSecond.onClick=[this]{showStereoPath();};
        stereoFirst.setTooltip("Show or hide the first measured trace");stereoSecond.setTooltip("Show or hide the second measured trace (foreground)");
        stereoFirst.setColour(ToggleButton::textColourId,accent);stereoSecond.setColour(ToggleButton::textColourId,Colour(0xffe9ad65));
        stereoOpacityLabel.setText("Front opacity",dontSendNotification);stereoOpacityLabel.setColour(Label::textColourId,muted);
        stereoOpacity.setSliderStyle(Slider::LinearHorizontal);stereoOpacity.setTextBoxStyle(Slider::TextBoxRight,false,58,22);stereoOpacity.setRange(0.,100.,1.);stereoOpacity.setTextValueSuffix("%");stereoOpacity.setValue(100.,dontSendNotification);stereoOpacity.setTooltip("Opacity of the foreground trace; single visible trace always stays opaque");
        stereoOpacity.onValueChange=[this]{plot.setForegroundOpacity(static_cast<float>(stereoOpacity.getValue()/100.));};
        stereoMethod.addItem("Direct broadband",1);stereoMethod.addItem("Signed impulse",2);stereoMethod.setSelectedId(1,dontSendNotification);
        stereoMethod.setTooltip("Broadband directly excites L, R, Mid and Side in separate runs. Impulse derives M/S from the L/R matrix.");
        stereoMethod.onChange=[this]{clearResult();status.setText("Stereo method changed - click Measure",dontSendNotification);};
        sweepKind.addItem("Level sweep",1);sweepKind.addItem("1D frequency sweep",2);sweepKind.addItem("2D spectrogram",3);sweepKind.addItem("Frequency x level map",4);sweepKind.setSelectedId(1,dontSendNotification);
        sweepMetric.addItem("THD",1);sweepMetric.addItem("THD+N",2);sweepMetric.addItem("Fundamental gain",3);
        for(int order=2;order<=20;++order)sweepMetric.addItem("H"+String(order),order+2);
        sweepMetric.setSelectedId(1,dontSendNotification);
        for(int density:{6,12,24,48,96})sweepDensity.addItem(String(density)+" points/oct",density);
        sweepDensity.setSelectedId(24,dontSendNotification);
        sweepBasis.addItem("Mono / legacy",1);sweepBasis.addItem("L/R",2);sweepBasis.addItem("M/S",3);sweepBasis.setSelectedId(1,dontSendNotification);
        for(int floor:{40,80,120,160,200,240})sweepFloor.addItem("Floor -"+String(floor)+" dB",floor);
        sweepFloor.setSelectedId(200,dontSendNotification);
        sweepStart.setText("20",false);sweepStop.setText("20000",false);sweepStart.setTooltip("Start frequency in Hz");sweepStop.setTooltip("Stop frequency in Hz");
        for(auto* e:{&sweepStart,&sweepStop})e->setInputRestrictions(12,"0123456789.");
        auto sweepChanged=[this]{clearResult();plot.clearHold();refreshLayout();status.setText("Sweep settings changed - click Measure",dontSendNotification);};
        sweepKind.onChange=sweepBasis.onChange=sweepDensity.onChange=sweepChanged;
        sweepStart.onTextChange=sweepStop.onTextChange=sweepChanged;
        sweepMetric.onChange=[this]{plot.clearHold();if(distortionMapSelected())updateDistortionMapDisplay();else showFrequencySweep();};sweepFloor.onChange=[this]{if(distortionMapSelected())updateDistortionMapDisplay();else if(spectrogramSelected())updateSpectrogramDisplay();else showFrequencySweep();};
        for(int density:{3,6,12,24,48})mapDensity.addItem(String(density)+" points/oct",density);mapDensity.setSelectedId(6,dontSendNotification);
        for(int db=-100;db<=0;db+=5){mapLow.addItem("Low "+String(db)+" dBFS",db+101);mapHigh.addItem("High "+String(db)+" dBFS",db+101);}
        mapLow.setSelectedId(41,dontSendNotification);mapHigh.setSelectedId(101,dontSendNotification);
        for(int db:{1,2,3,5,10,15,20})mapStep.addItem(String(db)+" dB step",db);mapStep.setSelectedId(5,dontSendNotification);
        mapDensity.onChange=mapLow.onChange=mapHigh.onChange=mapStep.onChange=sweepChanged;
        spectrogramCurve.addItem("Linear sweep",1);spectrogramCurve.addItem("Exponential sweep",2);spectrogramCurve.setSelectedId(2,dontSendNotification);
        for(int duration:{2,4,6,10,20,30})spectrogramDuration.addItem(String(duration)+" s",duration);spectrogramDuration.setSelectedId(6,dontSendNotification);
        for(int size:{512,1024,2048,4096,8192,16384})spectrogramFft.addItem("STFT "+String(size),size);spectrogramFft.setSelectedId(2048,dontSendNotification);
        spectrogramOverlap.addItem("50% overlap",2);spectrogramOverlap.addItem("75% overlap",4);spectrogramOverlap.addItem("87.5% overlap",8);spectrogramOverlap.setSelectedId(4,dontSendNotification);
        for(int ch=0;ch<=4;++ch)spectrogramChannel.addItem(opa::SpectrogramView::channelName(ch),ch+1);spectrogramChannel.setSelectedId(1,dontSendNotification);
        spectrogramAxis.addItem("Linear Hz",1);spectrogramAxis.addItem("Log Hz",2);spectrogramAxis.setSelectedId(1,dontSendNotification);
        for(int db:{-60,-40,-24,-12,0,12})spectrogramTop.addItem("Top "+String(db)+" dB",db+101);spectrogramTop.setSelectedId(101,dontSendNotification);
        spectrogramCurve.onChange=spectrogramDuration.onChange=spectrogramFft.onChange=spectrogramOverlap.onChange=spectrogramChannel.onChange=sweepChanged;
        spectrogramAxis.onChange=[this]{updateSpectrogramDisplay();};spectrogramTop.onChange=[this]{if(distortionMapSelected())updateDistortionMapDisplay();else updateSpectrogramDisplay();};
        spectrogramPng.onClick=[this]{exportSpectrogram(true);};spectrogramReset.onClick=[this]{spectrogramPlot.resetZoom();};spectrogramPng.setEnabled(false);
        for(int v:{20,50,100,200,500,1000,2000,5000,10000,15000,20000})toneFrequency.addItem(formatHz(v)+" tone",v);
        toneFrequency.setSelectedId(1000);
        toneView.addItem("Spectrum",1);toneView.addItem("Harmonics",2);toneView.addItem("Oscilloscope",3);toneView.addItem("Transfer XY (legacy)",4);toneView.addItem("Waveform scope",5);toneView.addItem("Transfer / hysteresis",6);
        toneView.setSelectedId(1);
        toneView.onChange=[this]{
            if(extendedScope()!=scopePlot.hasData()&&(valid||extendedScope()))clearResult();
            refreshLayout();setBusy(busy);
            if(!valid)status.setText("Click Measure to capture selected view",dontSendNotification);
        };
        for(int shape=0;shape<4;++shape)scopeShape.addItem(opa::ScopeView::shapeName(shape),shape+1);scopeShape.setSelectedId(1,dontSendNotification);
        for(int n:{1,2,4,8})scopeCycles.addItem(String(n)+" cycles",n);scopeCycles.setSelectedId(4,dontSendNotification);
        for(int ch=0;ch<5;++ch)scopeChannel.addItem(opa::ScopeView::channelName(ch),ch+1);scopeChannel.setSelectedId(1,dontSendNotification);
        auto scopeChanged=[this]{clearResult();status.setText("Scope settings changed - click Measure",dontSendNotification);};
        scopeShape.onChange=scopeCycles.onChange=scopeChannel.onChange=scopeChanged;
        scopeDelay.setSliderStyle(Slider::LinearHorizontal);scopeDelay.setTextBoxStyle(Slider::TextBoxRight,false,62,22);scopeDelay.setRange(-2048,2048,1);scopeDelay.setValue(0,dontSendNotification);scopeDelay.setTooltip("Output shift in samples, positive reads later output; display only");
        scopeDelay.onValueChange=[this]{updateScopeDisplay();};scopeReset.onClick=[this]{scopeDelay.setValue(0,sendNotificationSync);};
        scopeInput.setToggleState(true,dontSendNotification);scopeOutput.setToggleState(true,dontSendNotification);
        scopeInput.onClick=scopeOutput.onClick=[this]{updateScopeDisplay();};
        for(int t:{1,2,5,10,15,20,30,45,60})reverbDuration.addItem(String(t)+" s capture",t);reverbDuration.setSelectedId(5,dontSendNotification);
        for(int t:{1,5,10,20,50})reverbSettle.addItem("Settle "+String(t/10.,1)+" s",t);reverbSettle.setSelectedId(10,dontSendNotification);
        for(int ch=0;ch<5;++ch)reverbChannel.addItem(opa::ScopeView::channelName(ch),ch+1);reverbChannel.addItem("Stereo L/R",6);reverbChannel.addItem("True stereo 4ch",7);reverbChannel.setSelectedId(1,dontSendNotification);
        reverbExcitation.addItem("Direct impulse",1);reverbExcitation.addItem("Log sweep 2 s",2);reverbExcitation.addItem("Log sweep 5 s",3);reverbExcitation.setSelectedId(1,dontSendNotification);
        reverbPath.setTextWhenNothingSelected("IR path");irNormalize.setTooltip("Normalize all paths together; otherwise WAV is divided by excitation peak");irTrim.setTooltip("Trim trailing samples below -80 dB relative peak, keep 20 ms guard; preserve pre-delay");irLatency.setTooltip("Legacy cropped records only: prepend reported latency as silence; new captures already preserve actual measured timing");reverbWav.setTooltip("Export all captured paths as float32 WAV; true stereo order L->L, L->R, R->L, R->R");
        reverbView.addItem("Impulse response",1);reverbView.addItem("Energy decay",2);reverbView.addItem("Octave decay",3);reverbView.addItem("RT by band",4);reverbView.setSelectedId(2,dontSendNotification);
        reverbBand.addItem("Broadband",1);reverbBand.setSelectedId(1,dontSendNotification);
        for(int v:{40,60,80,100,120,160})reverbFloor.addItem("Floor -"+String(v)+" dB",v);reverbFloor.setSelectedId(80,dontSendNotification);
        auto reverbChanged=[this]{clearResult();status.setText("Reverb settings changed - click Measure",dontSendNotification);};
        reverbDuration.onChange=reverbSettle.onChange=reverbChannel.onChange=reverbExcitation.onChange=reverbChanged;
        reverbPath.onChange=[this]{selectReverbPath();};reverbWav.onClick=[this]{exportReverbWav();};reverbWav.setEnabled(false);
        reverbView.onChange=reverbBand.onChange=reverbFloor.onChange=[this]{updateReverbDisplay();};reverbRaw.onClick=[this]{exportReverb();};reverbRaw.setEnabled(false);reverbZoom.onClick=[this]{reverbPlot.resetZoom();};
        noiseMode.addItem("Silent input",1);noiseMode.addItem("Driven noise",2);noiseMode.addItem("Noise vs input level",3);noiseMode.setSelectedId(1,dontSendNotification);
        for(int n:{1024,2048,4096,8192,16384,32768,65536})noiseFft.addItem("FFT "+String(n),n);noiseFft.setSelectedId(16384,dontSendNotification);
        for(int n:{4,8,16,32,64})noiseAverages.addItem(String(n)+" averages",n);noiseAverages.setSelectedId(16,dontSendNotification);
        for(int ch=0;ch<5;++ch)noiseChannel.addItem(opa::ScopeView::channelName(ch),ch+1);noiseChannel.setSelectedId(1,dontSendNotification);
        for(int t:{1,5,10,20,50})noiseSettle.addItem("Settle "+String(t/10.,1)+" s",t);noiseSettle.setSelectedId(10,dontSendNotification);
        for(int v:{80,120,160,180,200,240,300})noiseFloor.addItem("Floor -"+String(v)+" dB",v);noiseFloor.setSelectedId(180,dontSendNotification);
        auto configureNoise=[this]{noiseView.clear(dontSendNotification);bool sweep=noiseMode.getSelectedId()==3;noiseView.addItem(sweep?"Noise RMS":"PSD (dBFS/Hz)",1);noiseView.addItem(sweep?"Carrier / noise":"Power per bin",2);noiseView.setSelectedId(1,dontSendNotification);};
        configureNoise();
        auto noiseChanged=[this]{clearResult();status.setText("Noise settings changed - click Measure",dontSendNotification);};
        noiseMode.onChange=[this,configureNoise,noiseChanged]{configureNoise();noiseChanged();refreshLayout();setBusy(busy);};
        noiseAverages.onChange=noiseChannel.onChange=noiseSettle.onChange=noiseFft.onChange=noiseChanged;
        noiseView.onChange=noiseFloor.onChange=[this]{updateNoiseDisplay();};
        dynamicsRun.addItem("Legacy dynamics",1);dynamicsRun.addItem("Continuous ramp",2);dynamicsRun.addItem("Configurable step",3);dynamicsRun.setSelectedId(1,dontSendNotification);
        dynamicView.addItem("Transfer curve",1);dynamicView.addItem("Input / output time",2);dynamicView.addItem("Gain vs time",3);dynamicView.setSelectedId(1,dontSendNotification);
        for(int db=-100;db<=0;db+=3){dynamicLow.addItem("Low "+String(db)+" dBFS",db+101);dynamicHigh.addItem("High "+String(db)+" dBFS",db+101);}
        // Explicit common settings not on the -100 + 3n grid.
        for(int db:{-60,-36,-24,-18,-12,-6,0})if((db+100)%3!=0){dynamicLow.addItem("Low "+String(db)+" dBFS",db+101);dynamicHigh.addItem("High "+String(db)+" dBFS",db+101);}
        dynamicLow.setSelectedId(41,dontSendNotification);dynamicHigh.setSelectedId(101,dontSendNotification);
        for(int ch=0;ch<5;++ch)dynamicChannel.addItem(opa::ScopeView::channelName(ch),ch+1);dynamicChannel.setSelectedId(1,dontSendNotification);
        for(int t:{1,2,5,10,20,50})dynamicSettle.addItem("Settle "+String(t/10.,1)+" s",t);dynamicSettle.setSelectedId(10,dontSendNotification);
        auto populateTimes=[this]{
            bool ramp=dynamicsRun.getSelectedId()==2;dynamicUp.clear(dontSendNotification);dynamicDown.clear(dontSendNotification);
            for(int t:{1,2,5,10,20,50,100,200,300}){
                if(ramp||t<=50)dynamicUp.addItem(String(ramp?"Up ":"Hold ")+String(t/10.,1)+" s",t);
                if(ramp||t<=100)dynamicDown.addItem(String(ramp?"Down ":"Release ")+String(t/10.,1)+" s",t);
            }
            dynamicUp.setSelectedId(ramp?50:10,dontSendNotification);dynamicDown.setSelectedId(ramp?50:20,dontSendNotification);
            dynamicView.setItemEnabled(1,ramp);dynamicView.setSelectedId(ramp?1:2,dontSendNotification);
        };
        populateTimes();
        auto dynamicChanged=[this]{clearResult();status.setText("Dynamics settings changed - click Measure",dontSendNotification);};
        dynamicsRun.onChange=[this,populateTimes,dynamicChanged]{populateTimes();dynamicChanged();refreshLayout();setBusy(busy);};
        dynamicLow.onChange=dynamicHigh.onChange=dynamicSettle.onChange=dynamicUp.onChange=dynamicDown.onChange=dynamicChannel.onChange=dynamicChanged;
        dynamicView.onChange=[this]{dynamicPlot.setView(dynamicView.getSelectedId()-1);};
        dynamicsView.addItem("Static curve",1);dynamicsView.addItem("Step envelope",2);dynamicsView.addItem("Gain vs time",3);dynamicsView.setSelectedId(1);
        dynamicsView.onChange=[this]{tonePlot.setMode(4+dynamicsView.getSelectedId());};
        for(int v:{-24,-18,-12,-6,0})stepHigh.addItem(String(v)+" dBFS high",101+v);
        stepHigh.setSelectedId(95);
        for(int v:{1,2,5})stepDuration.addItem(String(v)+" s hold",v);
        stepDuration.setSelectedId(1);
        analysis.onChange=[this]{refreshLayout();};
        updateView();
        hold.onClick=[this]{if(plot.hasData()){auto name=String(measurementMeta["type"])+" / "+String(measurementMeta["sample_rate_hz"])+" Hz / "+String(measurementMeta["requested_peak_dbfs"])+" dBFS";plot.hold(name);}};
        clearHold.onClick=[this]{plot.clearHold();};
        zoom.setClickingTogglesState(true);zoom.onClick=[this]{plot.setZoom(zoom.getToggleState());};
        discover.onClick=[this]{
            launch("Discovering plugin files...",supervised("opa_discover",{},15000),20000,[this](Result r){
                if(r.code==0)for(auto& p:StringArray::fromLines(r.output))
                    if((p.endsWithIgnoreCase(".vst3")||p.endsWithIgnoreCase(".clap"))&&!allPaths.contains(p))allPaths.add(p);
                rebuildLibrary();log.setText(r.output,false);status.setText(r.code==0?"Found "+String(allPaths.size())+" plugins - click one to open its interface":"Discovery failed (status "+String(r.code)+")",dontSendNotification);
            });
        };
        browse.onClick=[this]{
            chooser=std::make_unique<FileChooser>("Choose a VST3 or CLAP file or bundle",File{},"*");
            chooser->launchAsync(FileBrowserComponent::openMode|FileBrowserComponent::canSelectFiles|FileBrowserComponent::canSelectDirectories,
                [safe=Component::SafePointer<MainView>(this)](const FileChooser& fc){
                    if(auto* self=safe.getComponent()) {
                        auto f=fc.getResult();if(f==File{})return;
                        if(f.hasFileExtension("vst3;clap")){self->search.setText({},false);self->addPath(f.getFullPathName());self->rebuildLibrary();auto row=self->paths.indexOf(f.getFullPathName());if(row>=0){self->list.selectRow(row);if(self->currentPath==f.getFullPathName()&&!self->busy&&self->types.getSelectedId()>0&&!self->chainsOpen)self->editSelected();}}
                        else self->status.setText("Choose a .vst3 or .clap file or bundle",dontSendNotification);
                    }
                });
        };
        reference.onClick=[this]{startMeasurement(true);};
        inspect.onClick=[this]{scanTypes();};
        measure.onClick=[this]{startMeasurement(false);};
        setBusy(false);
        setSize(1200,800);
    }
    void beginWorkflowTest(const String& plugin){
        workflowTest=true;testStarted=Time::getMillisecondCounterHiRes();testPhase=-1;testPlugin=plugin;
        discover.onClick();
    }
    int workflowTestResult(){
        if(Time::getMillisecondCounterHiRes()-testStarted>120000)return 1;
        if(testPhase==-1&&!busy){
            if(!status.getText().startsWith("Found ")||!discover.isEnabled()||!list.isEnabled()||!linearTab.isEnabled()||autoRefresh.getToggleState())return 1;
            testPhase=0;addPath(testPlugin);list.selectRow(paths.indexOf(testPlugin));
        }
        if(testPhase==0&&sessionReady&&valid&&!sessionPending){
            if(autoRefresh.getToggleState()||!autoRefresh.isEnabled())return 1;
            testPhase=14;linearMethod.setSelectedId(2,dontSendNotification);linearMethod.onChange();
            if(autoRefresh.getToggleState()||!sessionPending)return 1;
        }
        if(testPhase==14&&sessionReady&&valid&&!sessionPending){
            if(autoRefresh.getToggleState())return 1;
            testPhase=15;linearMethod.setSelectedId(3,dontSendNotification);linearMethod.onChange();
            if(autoRefresh.getToggleState()||!sessionPending)return 1;
        }
        if(testPhase==15&&sessionReady&&valid&&!sessionPending){
            if(autoRefresh.getToggleState())return 1;
            if(!plot.hasData()||frequency!="48 kHz"||!gain.startsWith("-6.021")||
               sourceLabel.getText().containsIgnoreCase("internal reference")||!measure.isEnabled())return 1;
            editSelected();chainsOpen=true;refreshLayout();setBusy(busy);
            if(!chainChoice.isEnabled()||!addStage.isEnabled())return 1;
            chainChoice.setSelectedId(1,dontSendNotification);testPhase=1;addChainStage();
            if(!sessionClosing||queuedAddChain!=0)return 1;
        }
        if(testPhase==1&&!busy&&!sessionRunning){
            if(!savedStates.contains(pluginKey()))return 1;
            chainsOpen=true;refreshLayout();
            if(chains[0].size()!=1||queuedAddChain>=0)return 1;
            chainChoice.setSelectedId(1,dontSendNotification);addChainStage();
            chainChoice.setSelectedId(2,dontSendNotification);addChainStage();addChainStage();changeStage(false);
            if(chains[0].size()!=2||chains[1].size()!=2||!chains[1][1].bypass)return 1;
            testPhase=2;compareBoth();
        }
        if(testPhase==2&&!busy){
            auto image=createComponentSnapshot(getLocalBounds());
            if(!valid||!gain.startsWith("-6.021")||!sourceLabel.getText().startsWith("Chain B")||image.isNull())return 1;
            selectTab(8);nullDuration.setSelectedId(1,dontSendNotification);testPhase=3;startNull();
        }
        if(testPhase==3&&!busy){
            if(!valid||!nullResult||nullResult->selected.perfect||std::abs(nullResult->selected.relativeDb)>.001||
               std::abs(nullResult->gainFactor-.5)>.001||lastTables.size()<2)return 1;
            nullMatch.setToggleState(true,dontSendNotification);showNullResult();
            if(!nullResult||!nullResult->selected.perfect)return 1;
            nullMatch.setToggleState(false,dontSendNotification);nullRepeat.setToggleState(true,dontSendNotification);
            testPhase=4;startNull();
        }
        if(testPhase==4&&!busy){
            auto image=createComponentSnapshot(getLocalBounds());
            if(!valid||!nullResult||!nullResult->raw.perfect||!nullResult->selected.perfect||image.isNull())return 1;
            // Configure B's first reference stage through its actual worker state API.
            auto& stage=chains[1][0];MemoryBlock original;if(!chains[0][0].state.loadFileAsData(original))return 1;
            bool isClap=stage.path.endsWithIgnoreCase(".clap");
            StringArray args=isClap?StringArray{"--save-clap-state",stage.path,String(stage.index),"--state",stage.state.getFullPathName(),"--param","8","0.5","--save-state",stage.state.getFullPathName()}:
                StringArray{"--set-vst3-param",stage.path,String(stage.index),stage.state.getFullPathName(),"1","0.5"};
            auto result=runWorker(supervised(isClap?"opa_clap_probe":"opa_probe",args,15000),20000);
            MemoryBlock unchanged;
            if(result.code!=0||chains[0][0].state==stage.state||!chains[0][0].state.loadFileAsData(unchanged)||unchanged!=original)return 1;
            nullRepeat.setToggleState(false,dontSendNotification);chainChoice.setSelectedId(2,dontSendNotification);refreshChain();stageChoice.setSelectedId(1,dontSendNotification);
            testPhase=5;editChainStage();
        }
        if(testPhase==5&&stageEditing&&sessionReady){testPhase=6;closeSession();}
        if(testPhase==5&&!busy)return 1;
        if(testPhase==6&&!busy){
            if(chains[1][0].stateFailed||chains[1][0].revision!=2||chains[0][0].revision!=1)return 1;
            testPhase=7;compareBoth();
        }
        if(testPhase==7&&!busy){
            if(!valid||plot.magnitudeSpan()<3.||plot.heldMagnitudeSpan()>.01)return 1;
            selectTab(8);testPhase=8;startNull();
        }
        if(testPhase==8&&!busy){
            if(!valid||!nullResult||nullResult->raw.perfect||nullResult->aligned.perfect)return 1;
            selectTab(9);imdRun.setSelectedId(4,dontSendNotification);imdStrategy.setSelectedId(5,dontSendNotification);
            imdStart.setText("1000",false);imdStop.setText("2000",false);imdSpacing.setText("40",false);imdResolution.setSelectedId(1,dontSendNotification);imdStep.setSelectedId(60,dontSendNotification);
            fftSize.setSelectedId(16384,dontSendNotification);chainsOpen=false;chainsButton.setToggleState(false,dontSendNotification);refreshLayout();
            if(imdPreset.isVisible()||imdLow.isVisible()||imdHigh.isVisible()||!imdSpacing.isVisible())return 1;
            testPhase=9;startMeasurement(false);
        }
        if(testPhase==9&&!busy){
            if(!valid||!measure.isEnabled()||!linearTab.isEnabled()||!exportCsv.isEnabled()||offlineImdDir!=File{})return 1;
            if(std::none_of(lastTables.begin(),lastTables.end(),[](const auto& t){return t.id=="imd_map";}))return 1;
            testPhase=10;clearResult();editSelected();
        }
        if(testPhase==10&&sessionReady&&!sessionPending&&valid){
            if(!measure.isEnabled()||!linearTab.isEnabled()||!exportCsv.isEnabled())return 1;
            testPhase=11;closeSession();
        }
        if(testPhase==10&&!busy)return 1;
        if(testPhase==11&&!busy){
            if(!valid||!measure.isEnabled()||!linearTab.isEnabled()||!exportCsv.isEnabled())return 1;
            selectTab(3);testPhase=12;startMeasurement(false);
        }
        if(testPhase==12&&!busy){
            if(!valid||tonePlot.sweepCount()!=13||!measure.isEnabled()||!linearTab.isEnabled()||!exportCsv.isEnabled())return 1;
            testPhase=13;selectTab(2);
        }
        if(testPhase==13&&!busy){
            if(!valid||!plot.hasData()||!measure.isEnabled()||!linearTab.isEnabled())return 1;
            testPhase=16;startDeepCapture();return -1;
        }
        // Exercise the same async dialog callbacks as the interactive workflow.
        // Check that cancelling both stages leaves the actual tab hit-testable.
        auto deepUiReady=[this]{
            auto* hit=getComponentAt(getLocalPoint(&linearTab,linearTab.getLocalBounds().getCentre()));
            return !busy&&!deepChooser&&Component::getNumCurrentlyModalComponents()==0&&
                !linearTab.isCurrentlyBlockedByAnotherModalComponent()&&linearTab.isEnabled()&&
                measure.isEnabled()&&(hit==&linearTab||(hit&&linearTab.isParentOf(hit)));
        };
        if(testPhase==16&&!busy){
            if(auto* dialog=dynamic_cast<DeepConfigurationDialog*>(Component::getCurrentlyModalComponent())){
                testPhase=17;dialog->exitModalState(0);return -1;
            }
        }
        if(testPhase==17&&deepUiReady()&&status.getText()=="Deep Capture cancelled"){
            testPhase=18;startDeepCapture();return -1;
        }
        if((testPhase==18||testPhase==21)&&!busy){
            if(auto* dialog=dynamic_cast<DeepConfigurationDialog*>(Component::getCurrentlyModalComponent())){
                auto* setup=dialog->content->setup.get();
                if(!setup)return 1;
                auto& viewport=dialog->content->viewport;
                // Test containment and reachability, including a small window:
                // the original AlertWindow clipped this 1040px panel at x=95.
                if(!dialog->content->getLocalBounds().contains(viewport.getBounds())||
                   !dialog->content->getLocalBounds().contains(dialog->content->choose.getBounds())||
                   !setup->getLocalBounds().contains(setup->tests.getBounds()))return 1;
                viewport.setViewPosition(10000,10000);
                auto area=viewport.getViewArea();
                if(area.getRight()<setup->getWidth()||area.getBottom()<setup->getHeight())return 1;
                viewport.setViewPosition(0,0);
                if(testPhase==18){
                    auto smallSetup=std::make_shared<DeepSetupPanel>(StringArray{"Current saved state (no sweep)"}, "-18",stateDirectory.getChildFile("capture-presets"),true);
                    DeepConfigurationContent compactDialogContent(smallSetup);compactDialogContent.setSize(650,400);
                    compactDialogContent.viewport.setViewPosition(10000,10000);
                    auto end=compactDialogContent.viewport.getViewArea();
                    if(end.getRight()<smallSetup->getWidth()||end.getBottom()<smallSetup->getHeight()||
                       !compactDialogContent.getLocalBounds().contains(compactDialogContent.choose.getBounds()))return 1;
                }
                auto* axis=&setup->parameters.parameter;
                if(axis->getNumItems()<2)return 1;
                axis->setSelectedItemIndex(1,dontSendNotification);
                setup->parameters.values.setText("0,0",false);
                axis->onChange();
                if(dialog->content->choose.isEnabled()||dialog->content->statusLine.getText().isEmpty()||!dialog->content->getLocalBounds().contains(dialog->content->statusLine.getBounds()))return 1;
                axis->setSelectedItemIndex(0,dontSendNotification);
                setup->parameters.seconds.setText("0.25",false);
                setup->parameters.training.setText("sweep",false);
                axis->onChange();
                if(!dialog->content->choose.isEnabled())return 1;
                auto* panel=&setup->tests;
                // The presets and all checkboxes are present in the first modal.
                if(!panel->isVisible()||panel->boxes.size()!=opa::deepAnalysisIds().size())return 1;
                const bool firstCapture=testPhase==18;
                if(firstCapture){
                    int supplemental=-1,drum=-1;
                    for(int i=0;i<panel->presets.getNumItems();++i){
                        if(panel->presets.getItemText(i)=="Drum Toaster 2")drum=i;
                        if(panel->presets.getItemText(i)=="Drum Toaster 2 - transient supplement")supplemental=i;
                    }
                    if(drum<0||supplemental<0)return 1;
                    panel->presets.setSelectedItemIndex(supplemental,dontSendNotification);panel->presets.onChange();
                    if(panel->csv()!="transient-history")return 1;
                    panel->presets.setSelectedItemIndex(drum,dontSendNotification);panel->presets.onChange();
                    if(!panel->csv().contains("transient-history")||!panel->csv().contains("frequency-sweep"))return 1;
                    setup->parameters.rates.setText("44100,96000",false);axis->onChange();
                    if(!dialog->content->choose.isEnabled()||!setup->parameters.summary.getText().contains("2 rate/mode conditions"))return 1;
                    setup->parameters.rates.setText("44100,44100",false);axis->onChange();
                    if(dialog->content->choose.isEnabled())return 1;
                    setup->parameters.rates.setText("",false);axis->onChange();
                    panel->presets.setSelectedId(2,dontSendNotification);panel->presets.onChange();
                    if(panel->csv()!="linear,stereo,level-sweep")return 1;
                    panel->boxes[2]->setToggleState(false,dontSendNotification);panel->boxes[2]->onClick();
                    if(panel->csv()!="linear,level-sweep")return 1;
                    panel->apply("linear,static-compression");
                    panel->name.setText("Smoke test preset");panel->save.onClick();
                    if(!panel->directory.getChildFile("Smoke test preset.opa-tests").existsAsFile())return 1;
                    const auto previous=setup->fullSetup();
                    setup->parameters.rates.setText("44100,96000",false);
                    setup->parameters.engine.setText("48000,127,4096,-18,1000",false);
                    setup->parameters.extendedBandwidth.setToggleState(true,dontSendNotification);
                    setup->parameters.levels.setText("-24,-12",false);
                    panel->density.setSelectedId(1,dontSendNotification);
                    panel->repeatFixed.setToggleState(true,dontSendNotification);
                    panel->staticConfig="-30,-18,3,0.3,0.5,0.02,fixed";
                    panel->saveScope.setSelectedId(2,dontSendNotification);
                    panel->name.setText("Smoke full setup");panel->save.onClick();
                    auto savedFile=panel->directory.getChildFile("Smoke full setup.opa-setup");
                    if(!savedFile.existsAsFile())return 1;
                    auto snapshot=savedFile.loadFileAsString();
                    setup->loadFullSetup(previous);if(panel->changed)panel->changed();
                    int savedSetup=-1;for(int i=0;i<panel->presets.getNumItems();++i)
                        if(panel->presets.getItemText(i)=="User setup: Smoke full setup")savedSetup=i;
                    if(savedSetup<0)return 1;
                    panel->presets.setSelectedItemIndex(savedSetup,dontSendNotification);panel->presets.onChange();
                    if(setup->fullSetup()!=snapshot||!dialog->content->choose.isEnabled())return 1;
                    // Test-only selection must leave engine, rate, level and other setup untouched.
                    panel->presets.setSelectedId(2,dontSendNotification);panel->presets.onChange();
                    if(setup->parameters.rates.getText()!="44100,96000"||setup->parameters.levels.getText()!="-24,-12"||panel->densityId()!="compact")return 1;
                    setup->loadFullSetup(previous);if(panel->changed)panel->changed();
                }else{
                    int saved=-1;for(int i=0;i<panel->presets.getNumItems();++i)
                        if(panel->presets.getItemText(i)=="User: Smoke test preset")saved=i;
                    if(saved<0)return 1;
                    panel->presets.setSelectedItemIndex(saved,dontSendNotification);panel->presets.onChange();
                    if(panel->csv()!="linear,static-compression")return 1;
                    auto previous=setup->fullSetup();
                    int savedSetup=-1;for(int i=0;i<panel->presets.getNumItems();++i)
                        if(panel->presets.getItemText(i)=="User setup: Smoke full setup")savedSetup=i;
                    if(savedSetup<0)return 1;
                    panel->presets.setSelectedItemIndex(savedSetup,dontSendNotification);panel->presets.onChange();
                    if(setup->parameters.engine.getText()!="48000,127,4096,-18,1000"||setup->parameters.rates.getText()!="44100,96000"||panel->staticConfig!="-30,-18,3,0.3,0.5,0.02,fixed")return 1;
                    setup->loadFullSetup(previous);if(panel->changed)panel->changed();
                }
                panel->density.setSelectedId(4,dontSendNotification);panel->density.onChange();
                panel->repeatFixed.setToggleState(true,dontSendNotification);panel->repeatFixed.onClick();
                if(panel->densityId()!="adaptive"||!panel->repeatFixed.getToggleState())return 1;
                // The exact live preflight must reject an invalid custom
                // observation, and an actual short configured capture must run.
                panel->staticConfig="-30,-18,5,0.3,0.5,0.02,adaptive";
                panel->apply("static-compression");if(panel->changed)panel->changed();
                if(dialog->content->choose.isEnabled())return 1;
                panel->staticConfig="-30,-18,3,0.3,0.5,0.02,adaptive";
                if(firstCapture)panel->apply("-");
                if(panel->changed)panel->changed();
                if(!dialog->content->choose.isEnabled())return 1;
                testPhase=firstCapture?19:22;dialog->exitModalState(1);return -1;
            }
        }
        if((testPhase==19||testPhase==22)&&deepChooser){
            if(auto* dialog=dynamic_cast<FileChooserDialogBox*>(Component::getCurrentlyModalComponent())){
                bool accept=testPhase==22;
                if(!deepChooser->browser->isSaveMode()||deepChooser->browser->getActionVerb()!="Use folder")return 1;
                deepChooser->browser->setFileName(accept?"focus-test":"cancelled-test");
                testPhase=accept?23:20;dialog->exitModalState(accept?1:0);return -1;
            }
        }
        if(testPhase==20&&deepUiReady()&&status.getText()=="Deep Capture cancelled"){
            testPhase=21;startDeepCapture();return -1;
        }
        if(testPhase==23&&busy&&deepWorkerDeadlineMinutes>0&&(!deepProgressBar.isVisible()||!deepProgressLabel.isVisible()))return 1;
        if(testPhase==23&&deepUiReady()&&status.getText().startsWith("Deep Capture complete")){
            if(deepProgressBar.isVisible()||deepProgressLabel.isVisible())return 1;
            auto capture=stateDirectory.getChildFile("focus-test").getChildFile("OPA-deep-capture");
            auto obs=capture.getChildFile("point-1").getChildFile("analyses").getChildFile("level-1").getChildFile("static-compression").getChildFile("static_compressor_observation.csv");
            if(!capture.getChildFile("COMPLETE").existsAsFile()||!obs.existsAsFile()||stateDirectory.getChildFile("cancelled-test").exists())return 1;
            datasetButton.onClick();
            if(!datasetWindow||!datasetWindow->view().openDataset(capture,false))return 1;
            datasetWindow->setVisible(false);return 0;
        }
        if((testPhase==0||testPhase==14||testPhase==15)&&!busy&&!sessionRunning)return 1;
        return -1;
    }
    void reportWorkflowFailure(){
        std::cerr<<"Desktop workflow failed at phase "<<testPhase<<" | "<<status.getText().toStdString()<<"\n";
        if(diagnosticFile.existsAsFile())std::cerr<<diagnosticFile.loadFileAsString().toStdString()<<"\n";
    }
    bool canClose(){if(!busy)return true;if(sessionRunning&&!sessionPending&&!sessionClosing&&!cancelRequested)closeSession();else cancelActive("Closing requested");return false;}
    bool smokeStateRecovery(){
        auto key=String("state-recovery-fixture");auto file=stateDirectory.getChildFile("state-recovery-fixture.state");
        if(stateDirectory.createDirectory().failed())return false;
        failedLibraryStates.insert(key);
        bool ok=libraryStateDescription(key)=="Defaults (recent settings unavailable)";
        savedStates[key]=file;
        ok=ok&&libraryStateDescription(key)=="Defaults (recent settings unavailable)";
        if(!file.replaceWithText("fixture"))return false;
        ok=ok&&libraryStateDescription(key)=="Last saved settings (recent edits not saved)";
        failedLibraryStates.erase(key);ok=ok&&libraryStateDescription(key)=="Saved settings";
        file.deleteFile();savedStates.erase(key);return ok;
    }
    bool versionMatches(const String& expected) const {return sub.getText()==expected+"  /  AUDIO PLUGIN ANALYSIS";}
    bool smokeStartup(){
        diagnostic("SMOKE TEST","Startup formatting check");
        diagnosticResult("Synthetic failure check",Result{37,"synthetic plugin failure"});
        return versionMatches(OPA_APP_VERSION)&&!autoRefresh.getToggleState()&&diagnosticFile.existsAsFile()&&diagnosticFile.loadFileAsString().contains("exit=37")&&diagnosticFile.loadFileAsString().contains("synthetic plugin failure")&&gain==noValue&&thd==noValue&&thdn==noValue&&latency==noValue&&frequency==noValue&&
            noValue.length()==1&&noValue[0]==0x2014&&heading.getText()=="PLUGIN LIBRARY (0)"&&
            formatHz(48000)=="48 kHz"&&formatHz(44100)=="44.1 kHz"&&
            formatHz(9999.76)=="10 kHz"&&formatHz(10000.24)=="10 kHz"&&formatHz(12345)=="12.35 kHz";
    }
    bool smokeImdPairMap(Result r){
        analysis.setSelectedId(9,dontSendNotification);imdRun.setSelectedId(5,dontSendNotification);refreshLayout();handleImd(std::move(r));
        if(!valid||!imdPairPlot.hasData()||imdPairPlot.completed()!=6||!exportCsv.isEnabled()||lastTables.empty()||lastTables.front().id!="imd_pair_cell")return false;
        imdView.setSelectedId(7,dontSendNotification);updatePairDisplay();auto snap=createComponentSnapshot(getLocalBounds());imdRun.setSelectedId(1,dontSendNotification);refreshLayout();return !snap.isNull();
    }
    bool smokeDistortionMap(Result r){
        analysis.setSelectedId(3,dontSendNotification);sweepKind.setSelectedId(4,dontSendNotification);refreshLayout();
        handleDistortionMap(std::move(r));
        if(!valid||!distortionMapPlot.hasData()||distortionMapPlot.count()<10||!exportCsv.isEnabled()||lastTables.empty()||lastTables.front().id!="distortion_map_cell")return false;
        sweepMetric.setSelectedId(4,dontSendNotification);updateDistortionMapDisplay();
        auto snap=createComponentSnapshot(getLocalBounds());sweepMetric.setSelectedId(1,dontSendNotification);sweepKind.setSelectedId(1,dontSendNotification);refreshLayout();return !snap.isNull();
    }
    bool smokeSpectrogram(Result r){
        analysis.setSelectedId(3,dontSendNotification);sweepKind.setSelectedId(3,dontSendNotification);refreshLayout();
        if(r.output.getNumBytesAsUTF8()<=1024*1024)return false;
        handleSpectrogram(std::move(r));auto s=spectrogramPlot.data();
        if(!valid||!exportCsv.isEnabled()||!spectrogramPng.isEnabled()||!s||s->frames<100||s->db.size()!=s->frames*s->bins())return false;
        auto image=spectrogramPlot.fullResolutionImage();
        if(image.isNull()||image.getWidth()!=static_cast<int>(s->frames)||image.getHeight()!=static_cast<int>(s->bins()))return false;
        auto snap=createComponentSnapshot(getLocalBounds());sweepKind.setSelectedId(1,dontSendNotification);refreshLayout();return !snap.isNull();
    }
    bool smokeFrequencySweep(Result r){
        analysis.setSelectedId(3,dontSendNotification);sweepKind.setSelectedId(2,dontSendNotification);sweepBasis.setSelectedId(3,dontSendNotification);refreshLayout();
        handleFrequencySweep(std::move(r));
        if(!valid||!exportCsv.isEnabled()||lastTables.empty()||lastTables.front().id!="frequency_sweep"||plot.comparisonCount()!=2)return false;
        for(int ch:{3,4})for(auto& point:frequencyCurves[ch][2])if(std::abs(point.db+6.020599913)>1e-6)return false;
        sweepMetric.setSelectedId(3,dontSendNotification);showFrequencySweep();
        auto image=createComponentSnapshot(getLocalBounds());
        sweepKind.setSelectedId(1,dontSendNotification);refreshLayout();
        return !image.isNull();
    }
    bool smokeStereo(Result r){
        // Exercise the real worker-file reader, parser, every path and CSV at the default FFT.
        if(r.code!=0||r.output.getNumBytesAsUTF8()<=1024*1024||field(r.output,"stereo_end")!="1")return false;
        analysis.setSelectedId(10,dontSendNotification);updateView();handleStereo(std::move(r));
        if(!valid||!exportCsv.isEnabled()||lastCsv.isEmpty()||lastTables.empty()||lastTables.front().id!="stereo_point")return false;
        for(std::size_t id=0;id<stereoPoints.size();++id){
            const auto& points=stereoPoints[id];
            if(points.size()<1000)return false;
            const bool diagonal=id==0||id==3||id==4||id==7;
            for(const auto& p:points)if(diagonal?std::abs(p.db+6.020599913)>1e-6:p.db>-200)return false;
            stereoPath.setSelectedId(static_cast<int>(id+1),dontSendNotification);showStereoPath();
            if(!plot.hasData())return false;
        }
        stereoPath.setSelectedId(10,dontSendNotification);showStereoPath();
        if(plot.comparisonCount()!=2||!plot.hasData())return false;
        stereoFirst.setToggleState(false,dontSendNotification);showStereoPath();
        if(plot.comparisonCount()!=1||!plot.hasData())return false;
        stereoFirst.setToggleState(true,dontSendNotification);stereoSecond.setToggleState(false,dontSendNotification);showStereoPath();
        if(plot.comparisonCount()!=1||!plot.hasData()||plot.comparisonAlpha(0)!=1.f)return false;
        stereoFirst.setToggleState(false,dontSendNotification);showStereoPath();if(plot.hasData()||plot.comparisonCount()!=0)return false;
        stereoFirst.setToggleState(true,dontSendNotification);stereoSecond.setToggleState(true,dontSendNotification);showStereoPath();
        stereoOpacity.setValue(35,sendNotificationSync);if(plot.comparisonAlpha(0)!=1.f||std::abs(plot.comparisonAlpha(1)-.35f)>1e-6)return false;
        auto image=createComponentSnapshot(getLocalBounds());stereoOpacity.setValue(100,sendNotificationSync);return !image.isNull();
    }
    bool smokeAdvanced(Result r,int mode){
        analysis.setSelectedId(mode,dontSendNotification);updateView();handleAdvanced(std::move(r),mode);
        auto image=createComponentSnapshot(getLocalBounds());
        return valid&&tonePlot.hasData()&&!lastCsv.isEmpty()&&!image.isNull();
    }
    bool smokeAlias(Result r){
        analysis.setSelectedId(5,dontSendNotification);updateView();
        auto done=field(r.output,"alias_end")=="1";handleMeasurement(std::move(r));
        auto image=createComponentSnapshot(getLocalBounds());
        return done&&valid&&!image.isNull()&&thd=="0.000000 %";
    }
    bool smokeReverb(Result r){
        analysis.setSelectedId(12,dontSendNotification);refreshLayout();handleAdvanced(std::move(r),12);auto s=reverbPlot.data();
        if(!valid||!s||s->impulse.size()!=48000||s->bands.empty()||std::abs(s->impulse[0]-.5*std::pow(10.,-18./20.))>1e-7||s->bands[0].fit[1].seconds>=0||!exportCsv.isEnabled()||!reverbRaw.isEnabled()||!reverbWav.isEnabled())return false;
        auto snap=createComponentSnapshot(getLocalBounds());return !snap.isNull();
    }
    bool smokeNoise(Result r){
        analysis.setSelectedId(11,dontSendNotification);refreshLayout();handleAdvanced(std::move(r),11);
        auto image=createComponentSnapshot(getLocalBounds());return valid&&noisePlot.hasData()&&noisePlot.count()==2049&&exportCsv.isEnabled()&&!image.isNull()&&gain.startsWith("-300");
    }
    bool smokeExtendedDynamics(Result r){
        analysis.setSelectedId(4,dontSendNotification);dynamicsRun.setSelectedId(2,dontSendNotification);dynamicView.setSelectedId(1,dontSendNotification);refreshLayout();handleDynamics(std::move(r));
        if(!valid||!dynamicPlot.hasData()||dynamicPlot.data().points.size()!=300||!exportCsv.isEnabled()||lastTables.empty()||lastTables.front().id!="dynamic_sample")return false;
        for(auto& q:dynamicPlot.data().points)if(std::abs(q.gain+6.020599913)>1e-6)return false;
        auto image=createComponentSnapshot(getLocalBounds());dynamicsRun.setSelectedId(1,dontSendNotification);refreshLayout();return !image.isNull();
    }
    bool smokeDynamics(Result r) {
        analysis.setSelectedId(4,dontSendNotification);updateView();handleDynamics(std::move(r));
        auto image=createComponentSnapshot(getLocalBounds());
        return valid&&tonePlot.hasData()&&!image.isNull()&&gain.startsWith("-6.02")&&thd=="N/A"&&thdn=="N/A";
    }
    bool smokeScope(Result r){
        analysis.setSelectedId(1,dontSendNotification);toneView.setSelectedId(5,dontSendNotification);refreshLayout();handleMeasurement(std::move(r));
        if(!valid||!scopePlot.hasData()||scopePlot.data().input.size()!=192||!exportCsv.isEnabled()||lastTables.empty()||lastTables.front().id!="scope_sample")return false;
        for(std::size_t i=0;i<scopePlot.data().input.size();++i)if(std::abs(scopePlot.data().output[i]-.5*scopePlot.data().input[i])>1e-6)return false;
        toneView.setSelectedId(6,dontSendNotification);refreshLayout();auto image=createComponentSnapshot(getLocalBounds());toneView.setSelectedId(1,dontSendNotification);refreshLayout();return !image.isNull();
    }
    bool smokeTone(Result r) {
        analysis.setSelectedId(1,dontSendNotification);updateView();
        handleMeasurement(std::move(r));
        auto image=createComponentSnapshot(getLocalBounds());
        return valid&&tonePlot.hasData()&&!image.isNull()&&gain.startsWith("-6.021");
    }
    bool smokeResponse(Result r) {
        handleResponse(std::move(r));
        auto image=createComponentSnapshot(getLocalBounds());
        return valid&&plot.hasData()&&!image.isNull()&&gain.startsWith("-6.021")&&frequency=="48 kHz";
    }
    // Called by the independent window heartbeat even with no measurement timer.
    bool handleUiKey(const KeyPress& key){
        if(key.getKeyCode()==KeyPress::F5Key){uiTrace("KEY","F5 Measure");if(measure.isEnabled())startMeasurement(false);return true;}
        if(key.getKeyCode()==KeyPress::F6Key){uiTrace("KEY","F6 next analysis");if(linearTab.isEnabled())selectTab(analysis.getSelectedId()%12+1);return true;}
        if(key.getKeyCode()==KeyPress::F7Key){uiTrace("KEY","F7 search");if(search.isEnabled())search.grabKeyboardFocus();return true;}
        if(key.getKeyCode()==KeyPress::F8Key){uiTrace("KEY","F8 pause refresh");autoRefresh.setToggleState(false,dontSendNotification);return true;}
        if(key.getKeyCode()==KeyPress::F9Key){uiTrace("KEY","F9 Discover");if(discover.isEnabled())discover.onClick();return true;}
        return false;
    }
    void updateUiPulse(const String& renderer){uiPulse.setText(renderer+" | UI "+String(++uiPulseCount),dontSendNotification);}
    void uiTrace(const String& event,const String& extra={}){
        diagnostic("UI "+event,"busy="+String(busy?1:0)+" session="+String(sessionRunning?1:0)+" pending="+String(sessionPending?1:0)+
            " measure="+String(measure.isEnabled()?1:0)+" tabs="+String(linearTab.isEnabled()?1:0)+" cancel="+String(cancelWork.isEnabled()?1:0)+
            " export="+String(exportCsv.isEnabled()?1:0)+" | "+status.getText()+" | "+extra);
    }
    String uiComponentTag(Component* c)const{
        if(!c)return "none";
        if(c==this)return "main";
        if(c==getTopLevelComponent())return "window";
        // Component class and static button caption only; never editable text.
        auto name=String(typeid(*c).name());
        if(auto* b=dynamic_cast<Button*>(c);b&&isParentOf(b))name+="["+b->getButtonText()+"]";
        return name+" enabled="+String(c->isEnabled()?1:0);
    }
    String uiInputState(){
        auto mouse=Desktop::getInstance().getMainMouseSource();
        return "modal_count="+String(Component::getNumCurrentlyModalComponents())+
            " modal="+uiComponentTag(Component::getCurrentlyModalComponent())+
            " modal_blocked="+String(isCurrentlyBlockedByAnotherModalComponent()?1:0)+
            " hit_component="+uiComponentTag(getComponentAt(getMouseXYRelative()))+
            " mouse_component="+uiComponentTag(mouse.getComponentUnderMouse())+
            " dragging="+String(mouse.isDragging()?1:0)+
            " focus="+uiComponentTag(Component::getCurrentlyFocusedComponent());
    }
    void mouseDown(const MouseEvent& e) override{
        auto* c=e.eventComponent;
        uiTrace("COMPONENT DOWN",uiComponentTag(c));
        // Log analyzer controls, never text contents or clicks in other applications.
        for(auto* target:{&discover,&browse,&advanced,&chainsButton,&hardwareButton,&validationButton,&deepButton,&resumeButton,&replicaButton,&datasetButton,&measure,&cancelWork,&linearTab,&harmonicTab,&scopeTab,&dynamicsTab,&aliasTab,&sweepTab,&hammerTab,&perfTab,&nullTab,&imdTab,&stereoTab,&noiseTab,&reverbTab,&exportCsv,&editPlugin,&closeEditor,&openLogs}){
            if(c==target||(c&&target->isParentOf(c))){uiTrace("CLICK",target->getButtonText());return;}
        }
        if(c==&list||(c&&list.isParentOf(c)))uiTrace("CLICK","Plugin library");
        else if(c==&search||(c&&search.isParentOf(c)))uiTrace("CLICK","Plugin search");
    }
    void mouseUp(const MouseEvent& e) override{
        auto* c=e.eventComponent;
        uiTrace("COMPONENT UP",uiComponentTag(c));
        if(c==&discover||(c&&discover.isParentOf(c)))uiTrace("RELEASE","Discover");
        else if(c==&list||(c&&list.isParentOf(c)))uiTrace("RELEASE","Plugin library");
    }
    ~MainView() override {
        removeMouseListener(this);hardwareDeepClosing=true;hardwareDeep.reset();datasetWindow.reset();validationWindow.reset();hardwareWindow.reset();diagnostic("STOP","Application closing");stopTimer();if(busy&&workerCancel!=File{})workerCancel.replaceWithText("cancel\n");
        deepChooser.reset();presetChooser.reset();exportChooser.reset();chooser.reset();
        if(worker.joinable())worker.join();
        stateDirectory.deleteRecursively();
        setLookAndFeel(nullptr);
    }
    void paint(Graphics& g) override{
        g.fillAll(bg);
        auto area=getLocalBounds().reduced(12);
        area.removeFromTop(40);area.removeFromLeft(286);
        area.removeFromTop(34);auto cards=area.removeFromTop(56).reduced(0,3);
        bool dyn=analysis.getSelectedId()==4;
        bool hammer=analysis.getSelectedId()==6,perf=analysis.getSelectedId()==7;
        bool nullMode=analysis.getSelectedId()==8;
        bool imdMode=analysis.getSelectedId()==9;
        String labels[]={reverbSelected()?"EDT":noiseSelected()?"NOISE RMS":imdMode?"IMD ORDER 2":nullMode?"RAW NULL":hammer?"FIT RESIDUAL":perf?"MEAN BLOCK":dyn?"HIGH GAIN":"GAIN",reverbSelected()?"T20 (RT60)":noiseSelected()?"DC OFFSET":imdMode?"IMD ORDER 3":nullMode?"ALIGNED NULL":perf?"P95 BLOCK":dyn?"ATTACK":analysis.getSelectedId()==5?"ALIAS CAND.":"THD",reverbSelected()?"T30 (RT60)":noiseSelected()?"CARRIER / NOISE":imdMode?"IMD TOTAL 2-5":nullMode?"SELECTED NULL":perf?"BLOCK BUDGET %":dyn?"RELEASE":"THD+N",nullMode?"B-A LATENCY":"LATENCY",imdMode?"ACTUAL TONES":nullMode?"PEAK ERROR":"FREQ / RATE"};
        String values[]={gain,thd,thdn,latency,frequency};
        for(int i=0;i<5;++i){
            auto r=cards.removeFromLeft(cards.getWidth()/(5-i)).reduced(4);
            g.setColour(panel);g.fillRoundedRectangle(r.toFloat(),8);
            g.setColour(muted);g.setFont(13.0f);g.drawText(labels[i],r.reduced(8,4).removeFromTop(16),Justification::centredLeft);
            g.setColour(valid?accent:ink);g.setFont(17.0f);g.drawFittedText(values[i],r.reduced(8,4).withTrimmedTop(17),Justification::centredLeft,1);
        }
    }
    void resized() override{
        auto r=getLocalBounds().reduced(12);
        auto header=r.removeFromTop(34);title.setBounds(header.removeFromLeft(260));uiPulse.setBounds(header.removeFromRight(185));sub.setBounds(header);r.removeFromTop(6);
        auto left=r.removeFromLeft(274);r.removeFromLeft(12);
        heading.setBounds(left.removeFromTop(24));
        auto buttons=left.removeFromTop(32);discover.setBounds(buttons.removeFromLeft(buttons.getWidth()/2).reduced(2));browse.setBounds(buttons.reduced(2));
        search.setBounds(left.removeFromTop(32).reduced(2));
        auto captureRow=left.removeFromTop(30);chainsButton.setBounds(captureRow.removeFromLeft(captureRow.getWidth()/3).reduced(2));deepButton.setBounds(captureRow.removeFromLeft(captureRow.getWidth()/2).reduced(2));replicaButton.setBounds(captureRow.reduced(2));auto labs=left.removeFromTop(30);hardwareButton.setBounds(labs.removeFromLeft(labs.getWidth()/2).reduced(2));validationButton.setBounds(labs.reduced(2));auto targetRow=left.removeFromTop(28);resumeButton.setBounds(targetRow.removeFromRight(78).reduced(2));hardwareTarget.setBounds(targetRow.reduced(2));datasetButton.setBounds(left.removeFromTop(28).reduced(2));
        if(chainsOpen){
            chainSummary.setBounds(left.removeFromTop(22).reduced(2));
            auto select=left.removeFromTop(30);chainChoice.setBounds(select.removeFromLeft(95).reduced(2));addStage.setBounds(select.reduced(2));
            stageChoice.setBounds(left.removeFromTop(30).reduced(2));
            auto editors=left.removeFromTop(32);editStage.setBounds(editors.removeFromLeft(editors.getWidth()/2).reduced(2));liveChainButton.setBounds(editors.reduced(2));
            auto actions=left.removeFromTop(30);bypassStage.setBounds(actions.removeFromLeft(actions.getWidth()/2).reduced(2));removeStage.setBounds(actions.reduced(2));
            auto order=left.removeFromTop(28);moveStageUp.setBounds(order.removeFromLeft(order.getWidth()/2).reduced(2));moveStageDown.setBounds(order.reduced(2));
            auto files=left.removeFromTop(28);saveChains.setBounds(files.removeFromLeft(files.getWidth()/2).reduced(2));loadChains.setBounds(files.reduced(2));
            compareChains.setBounds(left.removeFromTop(32).reduced(2));
        }
        auto utility=left.removeFromBottom(32);advanced.setBounds(utility.removeFromLeft(utility.getWidth()/3).reduced(2));openLogs.setBounds(utility.removeFromLeft(utility.getWidth()/2).reduced(2));exportCsv.setBounds(utility.reduced(2));
        auto presetRow=left.removeFromBottom(32);savePreset.setBounds(presetRow.removeFromLeft(presetRow.getWidth()/2).reduced(2));loadPreset.setBounds(presetRow.reduced(2));
        if(advancedOpen&&clap()){
            auto valueRow=left.removeFromBottom(32);paramValue.setBounds(valueRow.removeFromLeft(valueRow.getWidth()/2).reduced(2));applyParam.setBounds(valueRow.reduced(2));
            paramChoice.setBounds(left.removeFromBottom(30).reduced(2));genericParams.setBounds(left.removeFromBottom(30).reduced(2));
        }
        if(advancedOpen)resetSettings.setBounds(left.removeFromBottom(30).reduced(2));
        list.setBounds(left.reduced(2));
        auto tabs=r.removeFromTop(34);int n=13;
        for(auto* tab:{&linearTab,&harmonicTab,&scopeTab,&dynamicsTab,&aliasTab,&sweepTab,&hammerTab,&perfTab,&nullTab,&imdTab,&stereoTab,&noiseTab,&reverbTab})tab->setBounds(tabs.removeFromLeft(tabs.getWidth()/n--).reduced(2));
        r.removeFromTop(56);
        auto pluginRow=r.removeFromTop(36);
        cancelWork.setBounds(pluginRow.removeFromRight(76).reduced(2));measure.setBounds(pluginRow.removeFromRight(125).reduced(2));if(hardwareMode()){if(analysis.getSelectedId()!=8)hardwareRaw.setBounds(pluginRow.removeFromRight(136).reduced(2));hardwareArm.setBounds(pluginRow.removeFromRight(132).reduced(2));}else{closeEditor.setBounds(pluginRow.removeFromRight(112).reduced(2));editPlugin.setBounds(pluginRow.removeFromRight(128).reduced(2));}
        details.setBounds(pluginRow.reduced(3,0));
        if(!hardwareMode()&&types.getNumItems()>1){types.setBounds(r.removeFromTop(30).reduced(2));}
        auto statusRow=r.removeFromTop(27);if(!hardwareMode()){autoRefresh.setBounds(statusRow.removeFromRight(112));driveMeters.setBounds(statusRow.removeFromRight(110));}status.setBounds(statusRow.reduced(3,0));
        if(deepProgressBar.isVisible()){
            auto progressRow=r.removeFromTop(27);
            deepProgressBar.setBounds(progressRow.removeFromLeft(std::min(240,progressRow.getWidth()/3)).reduced(3,3));
            deepProgressLabel.setBounds(progressRow.reduced(3,0));
        }
        auto config=r.removeFromTop(32);
        rate.setBounds(config.removeFromLeft(104).reduced(2));if(level.isVisible())level.setBounds(config.removeFromLeft(100).reduced(2));
        if(toneFrequency.isVisible())toneFrequency.setBounds(config.removeFromLeft(112).reduced(2));
        if(advancedOpen){block.setBounds(config.removeFromLeft(112).reduced(2));fftSize.setBounds(config.removeFromLeft(112).reduced(2));}else if(distortionMapSelected()||pairMapSelected())fftSize.setBounds(config.removeFromLeft(112).reduced(2));
        if(noiseSelected())noiseFft.setBounds(config.removeFromLeft(112).reduced(2));
        auto display=r.removeFromTop(32);
        toneView.setBounds(display.withWidth(155).reduced(2));dynamicsView.setBounds(display.withWidth(155).reduced(2));
        if(analysis.getSelectedId()==4){
            auto controls=display;dynamicsRun.setBounds(controls.removeFromLeft(165).reduced(2));
            if(extendedDynamics()){
                dynamicView.setBounds(controls.removeFromLeft(160).reduced(2));dynamicChannel.setBounds(controls.removeFromLeft(135).reduced(2));
                auto row=r.removeFromTop(30);dynamicLow.setBounds(row.removeFromLeft(135).reduced(2));dynamicHigh.setBounds(row.removeFromLeft(135).reduced(2));dynamicSettle.setBounds(row.removeFromLeft(125).reduced(2));dynamicUp.setBounds(row.removeFromLeft(125).reduced(2));dynamicDown.setBounds(row.removeFromLeft(135).reduced(2));
            }else{dynamicsView.setBounds(controls.removeFromLeft(150).reduced(2));stepHigh.setBounds(controls.removeFromLeft(125).reduced(2));stepDuration.setBounds(controls.removeFromLeft(100).reduced(2));}
        }
        phaseView.setBounds(display.removeFromLeft(150).reduced(2));
        if(reverbSelected()){
            auto controls=display.withX(r.getX()).withWidth(r.getWidth());reverbView.setBounds(controls.removeFromLeft(160).reduced(2));reverbBand.setBounds(controls.removeFromLeft(115).reduced(2));reverbChannel.setBounds(controls.removeFromLeft(130).reduced(2));reverbDuration.setBounds(controls.removeFromLeft(110).reduced(2));reverbExcitation.setBounds(controls.removeFromLeft(130).reduced(2));
            auto row=r.removeFromTop(30);reverbSettle.setBounds(row.removeFromLeft(130).reduced(2));reverbFloor.setBounds(row.removeFromLeft(130).reduced(2));reverbZoom.setBounds(row.removeFromLeft(95).reduced(2));reverbRaw.setBounds(row.removeFromLeft(125).reduced(2));reverbWav.setBounds(row.removeFromLeft(135).reduced(2));
            auto wav=r.removeFromTop(27);reverbPath.setBounds(wav.removeFromLeft(140).reduced(2));irNormalize.setBounds(wav.removeFromLeft(125));irTrim.setBounds(wav.removeFromLeft(115));irLatency.setBounds(wav.removeFromLeft(155));
        }
        if(noiseSelected()){
            auto controls=display;noiseMode.setBounds(controls.removeFromLeft(165).reduced(2));noiseView.setBounds(controls.removeFromLeft(160).reduced(2));noiseChannel.setBounds(controls.removeFromLeft(135).reduced(2));
            auto row=r.removeFromTop(30);noiseAverages.setBounds(row.removeFromLeft(130).reduced(2));noiseSettle.setBounds(row.removeFromLeft(135).reduced(2));noiseFloor.setBounds(row.removeFromLeft(130).reduced(2));
        }
        if(extendedScope()){
            auto row=r.removeFromTop(30);scopeShape.setBounds(row.removeFromLeft(120).reduced(2));scopeCycles.setBounds(row.removeFromLeft(105).reduced(2));scopeChannel.setBounds(row.removeFromLeft(135).reduced(2));scopeDelay.setBounds(row.removeFromLeft(215).reduced(2));scopeReset.setBounds(row.removeFromLeft(95).reduced(2));scopeInput.setBounds(row.removeFromLeft(65));scopeOutput.setBounds(row.removeFromLeft(75));
        }
        if(analysis.getSelectedId()==3){
            sweepKind.setBounds(display.withX(r.getX()).withWidth(160).reduced(2));
            if(frequencySweepSelected()){
                auto controls=r.removeFromTop(32);sweepMetric.setBounds(controls.removeFromLeft(150).reduced(2));sweepBasis.setBounds(controls.removeFromLeft(110).reduced(2));sweepDensity.setBounds(controls.removeFromLeft(125).reduced(2));sweepFloor.setBounds(controls.removeFromLeft(130).reduced(2));
                auto range=r.removeFromTop(30);sweepStart.setBounds(range.removeFromLeft(90).reduced(2));sweepStop.setBounds(range.removeFromLeft(90).reduced(2));hold.setBounds(range.removeFromLeft(85).reduced(2));clearHold.setBounds(range.removeFromLeft(85).reduced(2));zoom.setBounds(range.removeFromLeft(70).reduced(2));
            }else if(distortionMapSelected()){
                auto row=r.removeFromTop(30);sweepMetric.setBounds(row.removeFromLeft(140).reduced(2));spectrogramChannel.setBounds(row.removeFromLeft(130).reduced(2));mapDensity.setBounds(row.removeFromLeft(115).reduced(2));mapLow.setBounds(row.removeFromLeft(115).reduced(2));mapHigh.setBounds(row.removeFromLeft(115).reduced(2));mapStep.setBounds(row.removeFromLeft(100).reduced(2));
                auto range=r.removeFromTop(30);sweepStart.setBounds(range.removeFromLeft(90).reduced(2));sweepStop.setBounds(range.removeFromLeft(90).reduced(2));sweepFloor.setBounds(range.removeFromLeft(130).reduced(2));spectrogramTop.setBounds(range.removeFromLeft(115).reduced(2));
            }else if(spectrogramSelected()){
                auto row=r.removeFromTop(30);spectrogramCurve.setBounds(row.removeFromLeft(150).reduced(2));spectrogramDuration.setBounds(row.removeFromLeft(65).reduced(2));spectrogramFft.setBounds(row.removeFromLeft(110).reduced(2));spectrogramOverlap.setBounds(row.removeFromLeft(115).reduced(2));spectrogramChannel.setBounds(row.removeFromLeft(130).reduced(2));
                auto range=r.removeFromTop(30);sweepStart.setBounds(range.removeFromLeft(80).reduced(2));sweepStop.setBounds(range.removeFromLeft(80).reduced(2));spectrogramAxis.setBounds(range.removeFromLeft(100).reduced(2));sweepFloor.setBounds(range.removeFromLeft(125).reduced(2));spectrogramTop.setBounds(range.removeFromLeft(115).reduced(2));spectrogramReset.setBounds(range.removeFromLeft(85).reduced(2));spectrogramPng.setBounds(range.removeFromLeft(95).reduced(2));
            }
        }else if(analysis.getSelectedId()==10){
            stereoPath.setBounds(display.removeFromLeft(165).reduced(2));stereoMethod.setBounds(display.removeFromLeft(155).reduced(2));zoom.setBounds(display.removeFromLeft(65).reduced(2));
            auto toggles=r.removeFromTop(26);stereoFirst.setBounds(toggles.removeFromLeft(175).reduced(2));stereoSecond.setBounds(toggles.removeFromLeft(175).reduced(2));stereoOpacityLabel.setBounds(toggles.removeFromLeft(94));stereoOpacity.setBounds(toggles.removeFromLeft(200).reduced(2));
        }else{linearMethod.setBounds(display.removeFromLeft(136).reduced(2));hold.setBounds(display.removeFromLeft(85).reduced(2));clearHold.setBounds(display.removeFromLeft(85).reduced(2));zoom.setBounds(display.removeFromLeft(70).reduced(2));}
        if(analysis.getSelectedId()==9){
            auto first=r.removeFromTop(32);
            imdRun.setBounds(first.removeFromLeft(pairMapSelected()?205:180).reduced(2));
            if(imdStrategy.isVisible())imdStrategy.setBounds(first.removeFromLeft(195).reduced(2));
            imdView.setBounds(first.removeFromLeft(155).reduced(2));
            auto second=r.removeFromTop(32);
            if(imdPreset.isVisible())imdPreset.setBounds(second.removeFromLeft(190).reduced(2));
            if(imdLow.isVisible()){imdLowLabel.setBounds(second.removeFromLeft(65));imdLow.setBounds(second.removeFromLeft(78).reduced(2));}
            if(imdHigh.isVisible()){imdHighLabel.setBounds(second.removeFromLeft(68));imdHigh.setBounds(second.removeFromLeft(78).reduced(2));}
            imdRatioLabel.setBounds(second.removeFromLeft(65));imdRatio.setBounds(second.removeFromLeft(62).reduced(2));
            if(imdStep.isVisible())imdStep.setBounds(second.removeFromLeft(106).reduced(2));
            if(pairMapSelected()){imdPairFloor.setBounds(second.removeFromLeft(135).reduced(2));imdPairTop.setBounds(second.removeFromLeft(125).reduced(2));}
            if(imdStart.isVisible()){
                auto third=r.removeFromTop(32);imdResolution.setBounds(third.removeFromLeft(115).reduced(2));
                imdStartLabel.setBounds(third.removeFromLeft(55));imdStart.setBounds(third.removeFromLeft(64).reduced(2));
                imdStopLabel.setBounds(third.removeFromLeft(54));imdStop.setBounds(third.removeFromLeft(75).reduced(2));
                if(imdSpacing.isVisible()){imdSpacingLabel.setBounds(third.removeFromLeft(58));imdSpacing.setBounds(third.removeFromLeft(75).reduced(2));}
            }
        }
        if(analysis.getSelectedId()==8){
            auto first=r.removeFromTop(32);nullSignal.setBounds(first.removeFromLeft(135).reduced(2));nullDuration.setBounds(first.removeFromLeft(65).reduced(2));nullImport.setBounds(first.removeFromLeft(100).reduced(2));nullExport.setBounds(first.removeFromLeft(110).reduced(2));
            auto second=r.removeFromTop(28);nullChannels.setBounds(second.removeFromLeft(100).reduced(2));nullBasis.setBounds(second.removeFromLeft(100).reduced(2));nullAlign.setBounds(second.removeFromLeft(125));nullMatch.setBounds(second.removeFromLeft(110));if(hardwareMode())hardwareNullReset.setBounds(second.removeFromLeft(130).reduced(2));else nullRepeat.setBounds(second.removeFromLeft(130));
        }
        sourceLabel.setBounds(r.removeFromTop(20).reduced(3,0));
        if(advancedOpen){auto extra=r.removeFromBottom(30);inspect.setBounds(extra.removeFromLeft(115).reduced(2));reference.setBounds(extra.removeFromLeft(110).reduced(2));showMeasureEditors.setBounds(extra.removeFromLeft(220).reduced(2));log.setBounds(r.removeFromBottom(58).reduced(2));}
        plot.setBounds(r.reduced(2));tonePlot.setBounds(plot.getBounds());spectrogramPlot.setBounds(plot.getBounds());distortionMapPlot.setBounds(plot.getBounds());imdPairPlot.setBounds(plot.getBounds());scopePlot.setBounds(plot.getBounds());dynamicPlot.setBounds(plot.getBounds());noisePlot.setBounds(plot.getBounds());reverbPlot.setBounds(plot.getBounds());
    }
};
class Window final:public DocumentWindow,private Timer,private KeyListener{
    String previousNativeState,rendererName="Native";
    double lastHeartbeat=0;
    bool rendererOK=true;
#if JUCE_WINDOWS
    // Observe only queued mouse messages sent to this window on this GUI thread.
    // No global hook, no keyboard contents, no event interception or synthesis.
    inline static Window* nativeObserver=nullptr;
    HHOOK messageHook=nullptr;
    unsigned nativeDown=0,nativeUp=0,loggedDown=0,loggedUp=0;
    static LRESULT CALLBACK observeMessages(int code,WPARAM wp,LPARAM lp){
        if(code>=0&&wp==PM_REMOVE&&nativeObserver&&lp){
            auto* m=reinterpret_cast<const MSG*>(lp);
            auto hwnd=static_cast<HWND>(nativeObserver->getWindowHandle());
            if(hwnd&&m->hwnd&&(m->hwnd==hwnd||IsChild(hwnd,m->hwnd))){
                if(m->message==WM_LBUTTONDOWN||m->message==WM_LBUTTONDBLCLK)++nativeObserver->nativeDown;
                if(m->message==WM_LBUTTONUP)++nativeObserver->nativeUp;
            }
        }
        return CallNextHookEx(nullptr,code,wp,lp);
    }
#endif
    bool keyPressed(const KeyPress& key,Component*)override{
        if(auto* view=dynamic_cast<MainView*>(getContentComponent()))return view->handleUiKey(key);
        return false;
    }
    String nativeState(){
#if JUCE_WINDOWS
        auto hwnd=static_cast<HWND>(getWindowHandle());
        if(!hwnd)return "no HWND";
        auto classify=[hwnd](HWND w)->String{
            if(!w)return "none";
            if(w==hwnd||IsChild(hwnd,w))return "analyzer";
            DWORD pid=0;GetWindowThreadProcessId(w,&pid);
            return pid==GetCurrentProcessId()?"own-process-other-window":"external-window";
        };
        GUITHREADINFO info{};info.cbSize=sizeof(info);
        bool got=GetGUIThreadInfo(GetCurrentThreadId(),&info)!=0;
        POINT pt{};RECT rect{};String hit="outside";
        if(GetCursorPos(&pt)&&GetWindowRect(hwnd,&rect)&&PtInRect(&rect,pt))hit=classify(WindowFromPoint(pt));
        return "foreground="+classify(GetForegroundWindow())+" capture="+(got?classify(info.hwndCapture):String("unknown"))+
            " hit="+hit+" native_enabled="+String(IsWindowEnabled(hwnd)?1:0)+" gui_flags="+String(got?static_cast<int>(info.flags):-1)+
            " maximized="+String(IsZoomed(hwnd)?1:0)+" minimized="+String(IsIconic(hwnd)?1:0)+
            " client="+String(getWidth())+"x"+String(getHeight())+" caption_flags="+
            String(static_cast<int>(GetWindowLongPtrW(hwnd,GWL_STYLE)&(WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX)));
#else
        return "active="+String(isActiveWindow()?1:0);
#endif
    }
    void timerCallback()override{
        auto* view=dynamic_cast<MainView*>(getContentComponent());if(!view)return;
        auto state=nativeState();auto now=Time::getMillisecondCounterHiRes();
        view->updateUiPulse(rendererName);
#if JUCE_WINDOWS
        if(nativeDown!=loggedDown||nativeUp!=loggedUp){
            view->uiTrace("NATIVE MOUSE","down="+String(nativeDown-loggedDown)+" up="+String(nativeUp-loggedUp)+" | "+view->uiInputState());loggedDown=nativeDown;loggedUp=nativeUp;
        }
#endif
        if(state!=previousNativeState||now-lastHeartbeat>=5000){
            view->uiTrace(state!=previousNativeState?"WINDOW":"HEARTBEAT",state+" renderer="+rendererName+" | "+view->uiInputState());
            previousNativeState=state;lastHeartbeat=now;
        }
    }
public:
    Window():DocumentWindow("OpenPluginAnalyzer",bg,DocumentWindow::allButtons){
        setUsingNativeTitleBar(true);setContentOwned(new MainView(),true);
        setResizable(true,true);
        // Keep the restored client area within the usable desktop, including
        // room for the native title bar, borders and taskbar.
        auto* display=Desktop::getInstance().getDisplays().getPrimaryDisplay();
        auto work=display?display->userArea:juce::Rectangle<int>(0,0,1280,720);
        int w=std::max(720,std::min(1200,work.getWidth()-48));
        int h=std::max(480,std::min(700,work.getHeight()-80));
        setResizeLimits(std::min(1000,w),std::min(600,h),32768,32768);centreWithSize(w,h);setVisible(true);
#if JUCE_WINDOWS
        if(auto* peer=getPeer()){
            auto engines=peer->getAvailableRenderingEngines();int software=-1;
            for(int i=0;i<engines.size();++i)if(engines[i].containsIgnoreCase("software")||engines[i].containsIgnoreCase("GDI")){software=i;break;}
            if(software>=0)peer->setCurrentRenderingEngine(software);
            auto current=peer->getCurrentRenderingEngine();rendererOK=software>=0&&current==software;
            rendererName=rendererOK?String("Software"):engines[current];
            if(auto* view=dynamic_cast<MainView*>(getContentComponent()))view->uiTrace("RENDERER","available="+engines.joinIntoString(", ")+" active="+rendererName);
            repaint();
        }else rendererOK=false;
        if(auto hwnd=static_cast<HWND>(getWindowHandle()))ShowWindow(hwnd,SW_MAXIMIZE);
#else
        setFullScreen(true);
#endif
        addKeyListener(this);
#if JUCE_WINDOWS
        nativeObserver=this;messageHook=SetWindowsHookExW(WH_GETMESSAGE,&Window::observeMessages,nullptr,GetCurrentThreadId());
        if(auto* view=dynamic_cast<MainView*>(getContentComponent()))view->uiTrace("NATIVE INPUT",messageHook?"thread message observer active":"thread message observer unavailable");
#endif
        startTimer(500);
    }
    ~Window() override{
        stopTimer();removeKeyListener(this);
#if JUCE_WINDOWS
        if(messageHook)UnhookWindowsHookEx(messageHook);nativeObserver=nullptr;
#endif
    }
    bool softwareRendererReady()const{return rendererOK;}
    bool restoredControlsFit()const{
        auto* content=getContentComponent();return content&&content->getWidth()>=720&&content->getHeight()>=480;
    }
    bool startupMaximised()const{
#if JUCE_WINDOWS
        auto hwnd=static_cast<HWND>(const_cast<Window*>(this)->getWindowHandle());return hwnd&&IsZoomed(hwnd);
#else
        return isFullScreen();
#endif
    }
    void closeButtonPressed()override{if(auto* view=dynamic_cast<MainView*>(getContentComponent());view&&view->canClose())JUCEApplication::getInstance()->systemRequestedQuit();}
};
class App final:public JUCEApplication,private Timer{
    std::unique_ptr<Window> window;
    int windowTestPhase=0;
    void timerCallback()override{
        auto* view=window?dynamic_cast<MainView*>(window->getContentComponent()):nullptr;
        int result=view?view->workflowTestResult():1;
        if(result<0)return;
#if JUCE_WINDOWS
        if(result==0&&window){
            auto hwnd=static_cast<HWND>(window->getWindowHandle());
            auto style=hwnd?GetWindowLongPtrW(hwnd,GWL_STYLE):0;
            if(!hwnd||(style&(WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX))!=(WS_SYSMENU|WS_MINIMIZEBOX|WS_MAXIMIZEBOX))result=1;
            else if(windowTestPhase==0){if(!window->startupMaximised())result=1;else{ShowWindow(hwnd,SW_RESTORE);windowTestPhase=1;return;}}
            else if(windowTestPhase==1){if(IsZoomed(hwnd)||IsIconic(hwnd)||!window->restoredControlsFit())result=1;else{ShowWindow(hwnd,SW_MINIMIZE);windowTestPhase=2;return;}}
            else if(windowTestPhase==2){if(!IsIconic(hwnd))result=1;else{ShowWindow(hwnd,SW_MAXIMIZE);windowTestPhase=3;return;}}
        }
#endif
        stopTimer();bool ok=result==0&&window&&window->startupMaximised()&&window->softwareRendererReady();if(!ok&&view)view->reportWorkflowFailure();setApplicationReturnValue(ok?0:1);quit();
    }
public:
    const String getApplicationName()override{return "OpenPluginAnalyzer";}
    const String getApplicationVersion()override{return OPA_APP_VERSION;}
    void initialise(const String& commandLine)override{
        auto versionArgs=getCommandLineParameterArray();
        if(versionArgs.size()==2&&versionArgs[0]=="--check-version"){
            {MainView view;setApplicationReturnValue(getApplicationVersion()==versionArgs[1]&&view.versionMatches(versionArgs[1])?0:1);}
            quit();return;
        }
        if(commandLine.contains("--smoke-test")){
            {MainView view;view.setSize(1200,800);auto startupOK=view.smokeStartup()&&view.smokeStateRecovery();auto image=view.createComponentSnapshot(view.getLocalBounds());
             auto result=runWorker(supervised("opa_probe",{"--reference"},15000),20000);
             auto value=field(result.output,"gain_db");
             auto linearResult=runWorker(supervised("opa_probe",{"--linear-reference","48000","127","16384","-18"},15000),20000);
             if(!startupOK||image.isNull()||result.code!=0||value.isEmpty()||std::abs(value.getDoubleValue()+6.02059991)>0.000001||!view.smokeResponse(std::move(linearResult))||!view.smokeTone(std::move(result))||!view.smokeDynamics(runWorker(supervised("opa_probe",{"--reference","48000","512","16384","-18","1000","dynamics","-36","-6","0.1","0.1","0.2"},15000),20000))||!view.smokeAlias(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-6","10000","aliasing"},15000),20000))||!view.smokeAdvanced(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-6","1000","hammerstein"},15000),20000),6)||!view.smokeAdvanced(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-18","1000","performance"},15000),20000),7)||!view.smokeAdvanced(runWorker(supervised("opa_probe",{"--reference","48000","512","16384","-18","1000","imd","60","7000","4"},15000),20000),9)||!view.smokeStereo(runWorker(supervised("opa_probe",{"--reference","48000","512","65536","-18","1000","stereo"},15000),20000))||!view.smokeStereo(runWorker(supervised("opa_probe",{"--reference","48000","512","65536","-18","1000","stereo-broadband"},15000),20000))||!view.smokeFrequencySweep(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-18","1000","frequency-sweep","200","10000","6","2"},15000),20000))||!view.smokeSpectrogram(runWorker(supervised("opa_probe",{"--reference","48000","512","65536","-18","1000","spectrogram","20","20000","6","2048","4","0","1"},15000),20000))||!view.smokeDistortionMap(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-18","1000","distortion-map","500","2000","3","-20","0","10","0"},15000),20000))||!view.smokeImdPairMap(runWorker(supervised("opa_probe",{"--reference","48000","512","4096","-18","1000","imd-pair-map","0","0","1","4","500","1000","3","10","5"},15000),20000))||!view.smokeScope(runWorker(supervised("opa_probe",{"--reference","48000","127","4096","-18","1000","scope","2","4","3"},15000),20000))||!view.smokeExtendedDynamics(runWorker(supervised("opa_probe",{"--reference","48000","127","4096","-18","1000","dynamics-ramp","-60","0","0.1","0.1","0.1","3"},15000),20000))||!view.smokeNoise(runWorker(supervised("opa_probe",{"--reference","48000","127","4096","-18","1000","noise","0","4","3","0.1"},15000),20000))||!view.smokeReverb(runWorker(supervised("opa_probe",{"--reference","48000","127","4096","-18","1000","reverb","1","3","0.1"},15000),20000)))setApplicationReturnValue(1);}
            quit();return;
        }
        window=std::make_unique<Window>();
        auto args=getCommandLineParameterArray();
        if(args.size()==2&&args[0]=="--workflow-test"){
            if(auto* view=dynamic_cast<MainView*>(window->getContentComponent())){view->beginWorkflowTest(args[1]);startTimer(100);}
            else{setApplicationReturnValue(1);quit();}
        }
    }
    void shutdown()override{stopTimer();window.reset();}
};
}
START_JUCE_APPLICATION(App)
