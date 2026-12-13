// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "opa/spectrogram.hpp"
#include <memory>
namespace opa {
class SpectrogramView final:public juce::Component{
    using Rect=juce::Rectangle<int>;
    std::shared_ptr<const Spectrogram> data_;
    juce::Image raster_;
    int floor_=-140,ceil_=0;
    bool log_=false;
    double x0_=0,x1_=1,y0_=0,y1_=1;
    juce::Point<float> cursor_{-1,-1},drag_;
    double dx0_=0,dx1_=1,dy0_=0,dy1_=1;
    Rect graph()const{return getLocalBounds().withTrimmedLeft(58).withTrimmedRight(78).withTrimmedTop(25).withTrimmedBottom(38);}
    double minHz()const{return data_->rate/data_->fftSize;}
    double hz(double v)const{return log_?minHz()*std::pow(data_->rate/2/minHz(),v):v*data_->rate/2;}
    double vertical(double f)const{return log_?std::log(std::max(f,minHz())/minHz())/std::log(data_->rate/2/minHz()):f/(data_->rate/2);}
    juce::Colour colour(double db)const{
        const auto v=static_cast<float>(std::clamp((db-floor_)/double(ceil_-floor_),0.,1.));
        const juce::Colour a(0xff101c58),b(0xff176ed1),c(0xff26c8ae),d(0xfff4e84b),e(0xffe62920);
        if(v<.25f)return a.interpolatedWith(b,4*v);
        if(v<.5f)return b.interpolatedWith(c,4*v-1);
        if(v<.75f)return c.interpolatedWith(d,4*v-2);
        return d.interpolatedWith(e,4*v-3);
    }
    void invalidate(){raster_={};repaint();}
    void clampRange(double& a,double& b){auto w=std::clamp(b-a,.002,1.);a=std::clamp(a,0.,1.-w);b=a+w;}
    void renderRaster(){
        auto r=graph();if(!data_||r.isEmpty())return;
        int w=std::min(2048,r.getWidth()),h=std::min(1536,r.getHeight());
        raster_=juce::Image(juce::Image::RGB,w,h,false);
        juce::Image::BitmapData pixels(raster_,juce::Image::BitmapData::writeOnly);
        // Max-pool all source cells whose centers overlap a display pixel.
        // Never discard a narrow measured harmonic solely because the window is small.
        auto frames=data_->frames,bins=data_->bins();
        for(int y=0;y<h;++y){
            double lo=hz(y1_-(y+1.)/h*(y1_-y0_)),hi=hz(y1_-y/double(h)*(y1_-y0_));
            auto k0=std::min(bins-1,static_cast<std::size_t>(std::max(0.,std::ceil(lo*data_->fftSize/data_->rate-.5))));
            auto k1=std::min(bins-1,static_cast<std::size_t>(std::max(0.,std::floor(hi*data_->fftSize/data_->rate+.5))));
            for(int x=0;x<w;++x){
                double left=x0_+(x/double(w))*(x1_-x0_),right=x0_+((x+1.)/w)*(x1_-x0_);
                auto f0=std::min(frames-1,static_cast<std::size_t>(std::floor(left*frames)));
                auto f1=std::min(frames-1,static_cast<std::size_t>(std::max(0.,std::ceil(right*frames)-1)));
                float peak=-300;
                for(auto i=f0;i<=f1;++i)for(auto k=k0;k<=k1;++k)peak=std::max(peak,data_->at(i,k));
                pixels.setPixelColour(x,y,colour(peak));
            }
        }
    }
public:
    static juce::String channelName(int ch){const char* names[]={"Mono / legacy","Left","Right","Mid","Side"};return names[std::clamp(ch,0,4)];}
    bool hasData()const{return bool(data_);}
    std::shared_ptr<const Spectrogram> data()const{return data_;}
    void clear(){data_.reset();invalidate();}
    void setData(Spectrogram s){data_=std::make_shared<const Spectrogram>(std::move(s));resetZoom();}
    void resetZoom(){x0_=y0_=0;x1_=y1_=1;invalidate();}
    void setDisplay(int floor,int ceil,bool log){
        floor_=std::min(floor,ceil-10);ceil_=ceil;
        if(log_!=log){log_=log;y0_=0;y1_=1;}invalidate();
    }
    juce::Image fullResolutionImage()const{
        if(!data_)return {};
        juce::Image result(juce::Image::RGB,static_cast<int>(data_->frames),static_cast<int>(data_->bins()),false);
        juce::Image::BitmapData pixels(result,juce::Image::BitmapData::writeOnly);
        for(std::size_t i=0;i<data_->frames;++i)for(std::size_t k=0;k<data_->bins();++k)
            pixels.setPixelColour(static_cast<int>(i),static_cast<int>(data_->bins()-1-k),colour(data_->at(i,k)));
        return result;
    }
    void resized()override{invalidate();}
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.position;repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void mouseDown(const juce::MouseEvent& e)override{drag_=e.position;dx0_=x0_;dx1_=x1_;dy0_=y0_;dy1_=y1_;}
    void mouseDrag(const juce::MouseEvent& e)override{
        auto r=graph();if(!data_||!r.contains(drag_.roundToInt()))return;
        auto dx=(e.position.x-drag_.x)/r.getWidth()*(dx1_-dx0_),dy=(e.position.y-drag_.y)/r.getHeight()*(dy1_-dy0_);
        x0_=dx0_-dx;x1_=dx1_-dx;y0_=dy0_+dy;y1_=dy1_+dy;clampRange(x0_,x1_);clampRange(y0_,y1_);cursor_=e.position;invalidate();
    }
    void mouseDoubleClick(const juce::MouseEvent&)override{resetZoom();}
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel)override{
        auto r=graph();if(!data_||!r.contains(e.position.roundToInt()))return;
        double u=(e.position.x-r.getX())/r.getWidth(),v=1.-(e.position.y-r.getY())/r.getHeight(),factor=std::exp(-wheel.deltaY*1.5);
        auto zoom=[&](double& a,double& b,double anchor){auto center=a+anchor*(b-a),w=std::clamp((b-a)*factor,.002,1.);a=center-anchor*w;b=a+w;clampRange(a,b);};
        // Shift zooms frequency only, Ctrl zooms time only.
        if(!e.mods.isShiftDown())zoom(x0_,x1_,u);
        if(!e.mods.isCtrlDown())zoom(y0_,y1_,v);
        cursor_=e.position;invalidate();
    }
    void paint(juce::Graphics& g)override{
        using namespace juce;
        g.fillAll(Colour(0xff20252d));g.setColour(Colour(0xffa3aebc));g.setFont(12.f);
        auto r=graph();if(r.getWidth()<40||r.getHeight()<40)return;
        if(!data_){g.drawText("Click Measure to capture a 2D sine sweep",r,Justification::centred);return;}
        g.drawText("2D OUTPUT SPECTRUM | "+channelName(data_->channel)+" | "+String(static_cast<int>(data_->frames))+" x "+String(static_cast<int>(data_->bins()))+" | Hann | dBFS peak/bin",10,0,getWidth()-20,22,Justification::centredLeft);
        if(raster_.isNull())renderRaster();
        if(raster_.isValid()){g.setImageResamplingQuality(Graphics::lowResamplingQuality);g.drawImage(raster_,r.toFloat());}
        g.setFont(10.f);
        auto axis=Colour(0xffb6c1ce);
        for(int i=0;i<=5;++i){
            double u=x0_+(x1_-x0_)*i/5.;auto time=data_->time(0)+u*(data_->time(data_->frames-1)-data_->time(0));
            int x=r.getX()+r.getWidth()*i/5;g.setColour(axis);g.drawVerticalLine(x,r.getBottom(),r.getBottom()+4);g.drawText(String(time,2)+" s",x-33,r.getBottom()+5,66,14,Justification::centred);
        }
        for(int i=0;i<=6;++i){
            double f=hz(y0_+(y1_-y0_)*i/6.);int y=r.getBottom()-r.getHeight()*i/6;g.setColour(axis);g.drawHorizontalLine(y,r.getX()-4,r.getX());
            g.drawText(f>=1000?String(f/1000,2)+"k":String(f,0),0,y-7,51,14,Justification::centredRight);
        }
        auto bar=r.withX(r.getRight()+12).withWidth(13);
        for(int y=0;y<bar.getHeight();++y){g.setColour(colour(ceil_-(ceil_-floor_)*y/double(std::max(1,bar.getHeight()-1))));g.drawHorizontalLine(bar.getY()+y,bar.getX(),bar.getRight());}
        g.setColour(axis);for(int i=0;i<=4;++i)g.drawText(String(ceil_-(ceil_-floor_)*i/4)+" dB",bar.getRight()+4,bar.getY()+i*bar.getHeight()/4-7,52,14,Justification::centredLeft);
        g.drawText("Sweep time | output frequency (Hz) | scroll zoom, drag pan, double-click reset",r.withY(r.getBottom()+20).withHeight(16),Justification::centred);
        if(r.contains(cursor_.roundToInt())){
            auto u=x0_+(x1_-x0_)*(cursor_.x-r.getX())/r.getWidth(),v=y1_-(y1_-y0_)*(cursor_.y-r.getY())/r.getHeight();
            auto i=std::min(data_->frames-1,static_cast<std::size_t>(std::max(0.,std::floor(u*data_->frames))));
            auto k=std::min(data_->bins()-1,static_cast<std::size_t>(std::max(0.,std::round(hz(v)*data_->fftSize/data_->rate))));
            auto t=data_->time(i);String info=String(t,3)+" s | input "+String(data_->excitation(t),1)+" Hz | output "+String(k*data_->rate/data_->fftSize,1)+" Hz | "+String(data_->at(i,k),2)+" dBFS";
            g.setColour(Colours::white.withAlpha(.65f));g.drawVerticalLine(static_cast<int>(cursor_.x),r.getY(),r.getBottom());g.drawHorizontalLine(static_cast<int>(cursor_.y),r.getX(),r.getRight());
            auto label=r.withHeight(20).withWidth(std::min(520,r.getWidth()));g.setColour(Colour(0xff14171c).withAlpha(.95f));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);
        }
    }
};
}
