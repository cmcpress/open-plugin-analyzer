// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "opa/reverb.hpp"
#include <memory>
namespace opa {
class ReverbView final:public juce::Component{
    std::shared_ptr<const ReverbCapture> data_;
    int view_=0,band_=0,floor_=-80;
    std::size_t path_=0;std::vector<DecayBand> selectedBands_;
    double zoom_=1,offset_=0;
    juce::Point<int> cursor_{-1,-1};
    juce::Rectangle<int> graph()const{return getLocalBounds().withTrimmedLeft(64).withTrimmedRight(20).withTrimmedTop(43).withTrimmedBottom(40);}
    static juce::String name(double hz){return hz==0?juce::String("Broadband"):juce::String(hz,0)+" Hz";}
    static juce::String fit(double t){return t<0?juce::String("N/A"):juce::String(t,3)+" s";}
    static juce::Colour bandColour(int i){const juce::uint32 colours[]={0xff68d7c1,0xff9fa5ff,0xfff1b46b,0xff67b8ff,0xfff089a4,0xffb5d777,0xffbd8eff,0xfff1dd70,0xff84c5ba,0xffe19976};return juce::Colour(colours[i%10]);}
public:
    void clear(){data_.reset();selectedBands_.clear();path_=0;repaint();}
    bool hasData()const{return bool(data_);}
    std::shared_ptr<const ReverbCapture> data()const{return data_;}
    void setData(ReverbCapture r){data_=std::make_shared<const ReverbCapture>(std::move(r));path_=0;selectedBands_.clear();resetZoom();}
    const std::vector<DecayBand>& bands()const{return path_?selectedBands_:data_->bands;}
    void selectPath(std::size_t path){if(!data_||path>=data_->channels()||path==path_)return;auto b=path?reverbBands(data_->path(path),data_->rate,data_->hop):std::vector<DecayBand>{};path_=path;selectedBands_=std::move(b);repaint();}
    void display(int view,int band,int floor){view_=view;band_=band;floor_=floor;repaint();}
    void resetZoom(){zoom_=1;offset_=0;repaint();}
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void mouseDoubleClick(const juce::MouseEvent&)override{resetZoom();}
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& w)override{
        auto r=graph();if(!r.contains(e.getPosition())||view_==3)return;
        auto anchor=(e.position.x-r.getX())/r.getWidth();auto center=offset_+anchor/zoom_;zoom_=std::clamp(zoom_*std::exp(w.deltaY*2),1.,128.);offset_=std::clamp(center-anchor/zoom_,0.,1.-1./zoom_);repaint();
    }
    void paint(juce::Graphics& g)override{
        using namespace juce;const Colour text(0xffa3aebc),trace(0xff68d7c1);
        g.fillAll(Colour(0xff20252d));g.setColour(text);g.setFont(12.f);auto r=graph();
        if(r.getWidth()<50||r.getHeight()<40)return;
        if(!data_){g.drawText("Click Measure to capture a reverb impulse",r,Justification::centred);return;}
        auto& s=*data_;auto& samples=s.path(path_);auto& decay=bands();auto& b=decay[std::clamp(band_,0,static_cast<int>(decay.size())-1)];
        g.drawText(String(view_==0?"IMPULSE RESPONSE":view_==1?"SCHROEDER ENERGY DECAY":view_==2?"OCTAVE-BAND ENERGY DECAY":"REVERBERATION TIME BY BAND")+" | "+String(samples.size()/s.rate,2)+" s | "+String(s.pathName(path_))+" | "+name(b.hz),8,0,getWidth()-16,20,Justification::centredLeft);
        g.drawText("EDT "+fit(b.fit[0].seconds)+" | T20 "+fit(b.fit[1].seconds)+" | T30 "+fit(b.fit[2].seconds)+" | T20/T30 extrapolated to 60 dB",8,20,getWidth()-16,18,Justification::centredLeft);
        g.setFont(10.f);
        if(view_==3){
            double hi=.1;for(auto& q:decay)for(auto t:q.fit)hi=std::max(hi,t.seconds);
            auto width=r.getWidth()/static_cast<float>(decay.size());
            for(int j=0;j<=5;++j){auto y=r.getBottom()-r.getHeight()*j/5;g.setColour(Colour(0xff39424e));g.drawHorizontalLine(y,r.getX(),r.getRight());g.setColour(text);g.drawText(String(hi*j/5,2),0,y-7,58,14,Justification::centredRight);}
            for(std::size_t i=0;i<decay.size();++i){auto x=r.getX()+i*width;for(int k=0;k<3;++k){auto t=decay[i].fit[k].seconds;g.setColour(bandColour(k));auto xx=x+width*(.13f+.25f*k);if(t>=0){auto h=static_cast<float>(t/hi*r.getHeight());g.fillRect(xx,r.getBottom()-h,width*.22f,h);}else g.drawText("–",static_cast<int>(xx),r.getBottom()-18,static_cast<int>(width*.22f),14,Justification::centred);}
                g.setColour(text);g.drawText(decay[i].hz==0?"All":String(decay[i].hz,0),static_cast<int>(x),r.getBottom()+5,static_cast<int>(width),14,Justification::centred);}
            for(int k=0;k<3;++k){g.setColour(bandColour(k));g.drawText(k==0?"EDT":k==1?"T20":"T30",r.getX()+k*60,r.getBottom()+21,55,14,Justification::centredLeft);}return;
        }
        auto n=samples.size();double duration=n/s.rate,xmin=offset_*duration,xmax=(offset_+1/zoom_)*duration;
        double scale=1e-9;if(view_==0)for(auto v:samples)scale=std::max(scale,std::abs(double(v)));
        double lo=view_==0?-scale:floor_,hi=view_==0?scale:0;
        auto x=[&](double t){return r.getX()+static_cast<float>((t-xmin)/(xmax-xmin)*r.getWidth());};
        auto y=[&](double v){return r.getBottom()-static_cast<float>((std::clamp(v,lo,hi)-lo)/(hi-lo)*r.getHeight());};
        for(int i=0;i<=5;++i){auto px=r.getX()+r.getWidth()*i/5,py=r.getY()+r.getHeight()*i/5;g.setColour(Colour(0xff39424e));g.drawVerticalLine(px,r.getY(),r.getBottom());g.drawHorizontalLine(py,r.getX(),r.getRight());g.setColour(text);g.drawText(String(hi-(hi-lo)*i/5,view_==0?4:0),0,py-7,58,14,Justification::centredRight);g.drawText(String(xmin+(xmax-xmin)*i/5,3),px-32,r.getBottom()+5,64,14,Justification::centred);}
        if(view_==0){
            g.setColour(trace);
            for(int px=0;px<r.getWidth();++px){auto a=std::min(n-1,static_cast<std::size_t>((xmin+(xmax-xmin)*px/r.getWidth())*s.rate));auto z=std::min(n,static_cast<std::size_t>(std::ceil((xmin+(xmax-xmin)*(px+1)/r.getWidth())*s.rate)));z=std::max(a+1,z);auto mm=std::minmax_element(samples.begin()+a,samples.begin()+z);g.drawLine(static_cast<float>(r.getX()+px),y(*mm.first),static_cast<float>(r.getX()+px),y(*mm.second),1.f);}
        }else{
            auto draw=[&](const DecayBand& q,int col){Path path;bool started=false;for(std::size_t i=0;i<q.db.size();++i){auto t=i*s.hop/s.rate;if(t<xmin||t>xmax)continue;if(!started){path.startNewSubPath(x(t),y(q.db[i]));started=true;}else path.lineTo(x(t),y(q.db[i]));}g.setColour(bandColour(col));g.strokePath(path,PathStrokeType(1.4f));};
            if(view_==1)draw(b,0);else{for(std::size_t i=1;i<decay.size();++i)draw(decay[i],static_cast<int>(i));for(std::size_t i=1;i<decay.size();++i){g.setColour(bandColour(static_cast<int>(i)));g.drawText(name(decay[i].hz),r.getX()+static_cast<int>(i-1)*66,r.getBottom()+20,64,14,Justification::centredLeft);}}
        }
        if(view_!=2){g.setColour(text);g.drawText(view_==0?(s.stimulusOrigin?"Time from stimulus launch (s) | output amplitude":"Time after reported latency (s) | output amplitude"):"Time (s) | relative integrated energy (dB) | scroll zoom, double-click reset",r.withY(r.getBottom()+20).withHeight(15),Justification::centred);}
        if(r.contains(cursor_)){double t=xmin+(cursor_.x-r.getX())/double(r.getWidth())*(xmax-xmin);auto i=std::min(n-1,static_cast<std::size_t>(t*s.rate));String info=String(i/s.rate,5)+" s | "+(view_==0?String(samples[i],8):String(b.db[std::min(b.db.size()-1,i/s.hop)],2)+" dB ("+name(b.hz)+")");auto label=r.withHeight(20).withWidth(std::min(430,r.getWidth()));g.setColour(Colour(0xff14171c));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);}
    }
};
}

