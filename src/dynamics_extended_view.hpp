// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "opa/dynamics_extended.hpp"
namespace opa {
class DynamicView final:public juce::Component{
    DynamicCapture data_;
    int view_=0;
    juce::Point<int> cursor_{-1,-1};
    juce::Rectangle<int> graph()const{return getLocalBounds().withTrimmedLeft(62).withTrimmedRight(18).withTrimmedTop(48).withTrimmedBottom(40);}
public:
    bool hasData()const{return !data_.points.empty();}
    const DynamicCapture& data()const{return data_;}
    void clear(){data_={};repaint();}
    void setData(DynamicCapture data){data_=std::move(data);repaint();}
    void setView(int v){view_=v;repaint();}
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void paint(juce::Graphics& g)override{
        using namespace juce;
        const Colour text(0xffa3aebc),first(0xff68d7c1),second(0xfff1b46b),third(0xff9fa5ff);
        g.fillAll(Colour(0xff20252d));g.setColour(text);g.setFont(12.f);auto r=graph();
        if(r.getWidth()<50||r.getHeight()<40)return;
        if(!hasData()){g.drawText("Click Measure to capture continuous dynamics",r,Justification::centred);return;}
        bool curve=view_==0&&data_.ramp,gain=view_==2;
        auto& points=data_.points;
        double xmin=curve?data_.low:0,xmax=curve?data_.high:1000*(data_.settle+data_.up+data_.down);
        double ymin=gain?-6:data_.low,ymax=gain?6:data_.high;
        for(auto& p:points){auto v=gain?p.gain:p.output;ymin=std::min(ymin,v);ymax=std::max(ymax,v);if(!curve&&!gain){ymin=std::min(ymin,p.input);ymax=std::max(ymax,p.input);}}
        ymin=std::floor(ymin/6)*6;ymax=std::ceil(ymax/6)*6;if(ymax<=ymin)ymax=ymin+6;
        auto x=[&](double v){return r.getX()+static_cast<float>((v-xmin)/(xmax-xmin)*r.getWidth());};
        auto y=[&](double v){return r.getBottom()-static_cast<float>((v-ymin)/(ymax-ymin)*r.getHeight());};
        const char* channels[]={"Mono / legacy","Left","Right","Mid","Side"};
        g.drawText(String(data_.ramp?"CONTINUOUS LEVEL RAMP":"CONFIGURABLE STEP")+" | "+channels[std::clamp(data_.channel,0,4)]+" | "+String(data_.hz,2)+" Hz | "+String(static_cast<int>(points.size()))+" cycles",8,0,getWidth()-16,18,Justification::centredLeft);
        String fit;
        if(data_.ramp){fit=data_.fit.valid?"Estimated threshold "+String(data_.fit.threshold,1)+" dBFS | ratio "+String(data_.fit.ratio,2)+":1 | knee "+String(data_.fit.knee,1)+" dB | fit RMSE "+String(data_.fit.error,2)+" dB":"Compressor fit unavailable (insufficient or rate-dependent compression)";}
        else fit="Attack "+(data_.attack<0?String("N/A"):String(data_.attack,2)+" ms")+" | Release "+(data_.release<0?String("N/A"):String(data_.release,2)+" ms")+" | observed 63.2% crossing";
        g.drawText(fit,8,17,getWidth()-16,15,Justification::centredLeft);
        g.setFont(10.f);g.setColour(first);g.drawText(curve?"Ascending":gain?"Gain (dB)":"Input",8,32,135,14,Justification::centredLeft);
        g.setColour(second);g.drawText(curve?"Descending":gain?"":"Output",145,32,135,14,Justification::centredLeft);
        for(int i=0;i<=6;++i){
            auto px=r.getX()+r.getWidth()*i/6,py=r.getY()+r.getHeight()*i/6;
            g.setColour(Colour(0xff39424e));g.drawVerticalLine(px,r.getY(),r.getBottom());g.drawHorizontalLine(py,r.getX(),r.getRight());
            g.setColour(text);g.drawText(String(ymax-(ymax-ymin)*i/6,1),0,py-7,56,14,Justification::centredRight);
            g.drawText(curve?String(xmin+(xmax-xmin)*i/6,1):String((xmin+(xmax-xmin)*i/6)/1000,2),px-32,r.getBottom()+4,64,14,Justification::centred);
        }
        auto draw=[&](int kind,Colour colour){
            Path path;bool started=false;
            for(auto& p:points){if(curve&&p.segment!=kind){started=false;continue;}double px=curve?p.input:p.ms,py=curve?p.output:gain?p.gain:kind==0?p.input:p.output;auto xx=x(px),yy=y(py);if(!started){path.startNewSubPath(xx,yy);started=true;}else path.lineTo(xx,yy);}
            g.setColour(colour);g.strokePath(path,PathStrokeType(1.4f));
        };
        if(curve){
            g.setColour(text.withAlpha(.5f));g.drawLine(x(xmin),y(xmin),x(xmax),y(xmax),.7f);draw(1,first);draw(2,second);
        }else{
            if(gain)draw(0,first);else{draw(0,first);draw(1,second);}
            g.setColour(third.withAlpha(.7f));for(auto t:{data_.settle,data_.settle+data_.up})g.drawVerticalLine(static_cast<int>(x(t*1000)),r.getY(),r.getBottom());
        }
        g.setColour(text);g.drawText(curve?"Input fundamental (dBFS) | vertical: output fundamental (dBFS)":gain?"Time (s) | vertical: gain (dB)":"Time (s) | vertical: fundamental (dBFS)",r.withY(r.getBottom()+20).withHeight(15),Justification::centred);
        if(r.contains(cursor_)){
            auto v=xmin+(cursor_.x-r.getX())/double(r.getWidth())*(xmax-xmin);
            const DynamicSample* nearest=nullptr;double distance=std::numeric_limits<double>::infinity();
            for(auto& p:points){if(curve&&p.segment==0)continue;auto dx=(x(curve?p.input:p.ms)-cursor_.x),dy=y(curve?p.output:gain?p.gain:p.output)-cursor_.y;double dist=curve?dx*dx+dy*dy:std::abs(p.ms-v);if(dist<distance){distance=dist;nearest=&p;}}
            if(nearest){auto p=*nearest;auto info=String(p.ms/1000,4)+" s | input "+String(p.input,3)+" dBFS | output "+String(p.output,3)+" dBFS | gain "+String(p.gain,3)+" dB";auto label=r.withHeight(20).withWidth(std::min(640,r.getWidth()));g.setColour(Colour(0xff14171c));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);}
        }
    }
};
}
