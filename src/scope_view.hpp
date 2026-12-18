// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "opa/scope.hpp"
#include <array>
#include <limits>
namespace opa {
class ScopeView final:public juce::Component{
    ScopeCapture data_;
    int delay_=0;
    bool xy_=false,showInput_=true,showOutput_=true;
    juce::Point<int> cursor_{-1,-1};
    juce::Rectangle<int> graph()const{return getLocalBounds().withTrimmedLeft(65).withTrimmedRight(18).withTrimmedTop(38).withTrimmedBottom(36);}
    bool usable(std::size_t i)const{auto j=static_cast<long long>(i)+delay_;return j>=0&&j<static_cast<long long>(data_.output.size());}
    double output(std::size_t i)const{return data_.output[static_cast<std::size_t>(static_cast<long long>(i)+delay_)];}
public:
    void clear(){data_={};repaint();}
    bool hasData()const{return !data_.input.empty();}
    const ScopeCapture& data()const{return data_;}
    void setData(ScopeCapture s){data_=std::move(s);repaint();}
    void setDisplay(bool xy,int delay,bool in,bool out){xy_=xy;delay_=delay;showInput_=in;showOutput_=out;repaint();}
    static const char* shapeName(int n){const char* names[]={"Sine","Triangle","Square","Sawtooth"};return names[std::clamp(n,0,3)];}
    static const char* channelName(int n){const char* names[]={"Mono / legacy","Left","Right","Mid","Side"};return names[std::clamp(n,0,4)];}
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void paint(juce::Graphics& g)override{
        using namespace juce;
        const Colour text(0xffa3aebc),inputColour(0xff68d7c1),outputColour(0xfff1b46b),descending(0xff9fa5ff);
        g.fillAll(Colour(0xff20252d));g.setColour(text);g.setFont(12.f);
        auto r=graph();if(r.getWidth()<50||r.getHeight()<40)return;
        if(!hasData()){g.drawText("Click Measure to capture a waveform",r,Justification::centred);return;}
        auto n=data_.input.size();
        double maxIn=1e-6,maxOut=1e-6;
        for(std::size_t i=0;i<n;++i){maxIn=std::max(maxIn,std::abs(data_.input[i]));if(usable(i))maxOut=std::max(maxOut,std::abs(output(i)));}
        double sx=xy_?std::max(maxIn,maxOut):1.,sy=std::max(maxIn,maxOut)*1.08;
        if(xy_)sx=sy;
        auto x=[&](double v){return r.getX()+static_cast<float>((xy_?(v/sx+1)*.5:v)*r.getWidth());};
        auto y=[&](double v){return r.getCentreY()-static_cast<float>(v/sy*r.getHeight()*.5);};
        auto title=String(xy_?"TRANSFER / HYSTERESIS XY":"INPUT / OUTPUT WAVEFORM")+" | "+shapeName(data_.shape)+" | "+channelName(data_.channel)+" | "+String(data_.hz,2)+" Hz | "+String(static_cast<int>(n))+" samples";
        g.drawText(title,10,0,getWidth()-20,18,Justification::centredLeft);
        g.setFont(11.f);g.setColour(inputColour);g.drawText(xy_?"Ascending input":"Input",10,18,128,16,Justification::centredLeft);
        g.setColour(xy_?descending:outputColour);g.drawText(xy_?"Descending input":"Output",145,18,150,16,Justification::centredLeft);
        g.setColour(text);g.drawText("Output shift: "+String(delay_)+" samples (reported latency removed)",300,18,std::max(1,getWidth()-310),16,Justification::centredLeft);
        g.setFont(10.f);
        for(int i=0;i<=4;++i){
            auto px=r.getX()+r.getWidth()*i/4,py=r.getY()+r.getHeight()*i/4;
            g.setColour(Colour(0xff39424e));g.drawVerticalLine(px,r.getY(),r.getBottom());g.drawHorizontalLine(py,r.getX(),r.getRight());
            g.setColour(text);g.drawText(String(sy*(1-i/2.),3),0,py-7,59,14,Justification::centredRight);
            g.drawText(xy_?String(sx*(i/2.-1),3):String(1000.*(n-1)*i/4/data_.rate,2),px-33,r.getBottom()+4,66,14,Justification::centred);
        }
        if(xy_){
            // Segment colour shows instantaneous direction, not a proof of memory.
            Path up,down;
            for(std::size_t i=1;i<n;++i)if(usable(i-1)&&usable(i)){
                auto& path=data_.input[i]>=data_.input[i-1]?up:down;
                path.startNewSubPath(x(data_.input[i-1]),y(output(i-1)));path.lineTo(x(data_.input[i]),y(output(i)));
            }
            g.setColour(inputColour.withAlpha(.85f));g.strokePath(up,PathStrokeType(1.3f));g.setColour(descending.withAlpha(.85f));g.strokePath(down,PathStrokeType(1.3f));
        }else{
            auto draw=[&](bool in,Colour colour){Path path;bool started=false;
                for(std::size_t i=0;i<n;++i){if(!in&&!usable(i)){started=false;continue;}auto px=x(i/double(n-1)),py=y(in?data_.input[i]:output(i));if(!started){path.startNewSubPath(px,py);started=true;}else path.lineTo(px,py);}
                g.setColour(colour);g.strokePath(path,PathStrokeType(1.3f));};
            if(showInput_)draw(true,inputColour);if(showOutput_)draw(false,outputColour);
        }
        g.setColour(text);g.drawText(xy_?"Input amplitude | vertical: output amplitude | branch colour follows input direction":"Time (ms) | vertical: amplitude (full scale = 1)",r.withY(r.getBottom()+19).withHeight(15),Justification::centred);
        if(r.contains(cursor_)){
            String info;
            if(xy_){auto a=(2.*(cursor_.x-r.getX())/r.getWidth()-1)*sx,b=(1.-2.*(cursor_.y-r.getY())/r.getHeight())*sy;info="Cursor input "+String(a,5)+" | output "+String(b,5);}
            else{auto i=std::min(n-1,static_cast<std::size_t>(std::llround((cursor_.x-r.getX())/double(r.getWidth())*(n-1))));info=String(1000*i/data_.rate,4)+" ms | in "+String(data_.input[i],6)+" | out "+(usable(i)?String(output(i),6):String("N/A"));}
            auto label=r.withHeight(20).withWidth(std::min(570,r.getWidth()));g.setColour(Colour(0xff14171c));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);
        }
    }
};
}
