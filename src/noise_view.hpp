// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include <cmath>
#include <algorithm>
#include <stdexcept>
namespace opa {
class NoiseView final:public juce::Component{
    struct Point{double x,a,b;bool valid=true;};
    std::vector<Point> points_;
    int mode_=0,view_=0,floor_=-180;
    juce::String summary_;
    juce::Point<int> cursor_{-1,-1};
public:
    bool hasData()const{return !points_.empty();}
    std::size_t count()const{return points_.size();}
    void clear(){points_.clear();summary_.clear();repaint();}
    void display(int view,int floor){view_=view;floor_=floor;repaint();}
    void load(const juce::String& raw,int mode,int expected){
        std::vector<Point> data;
        for(auto& line:juce::StringArray::fromLines(raw)){
            if(!line.startsWith(mode==2?"noise_summary=":"noise_psd="))continue;
            auto row=juce::StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
            if(row.size()!=(mode==2?7:4))throw std::runtime_error("Invalid noise row");
            Point p=mode==2?Point{row[0].getDoubleValue(),row[2].getDoubleValue(),row[5].getDoubleValue(),row[6].getIntValue()!=0}:Point{row[0].getDoubleValue(),row[2].getDoubleValue(),row[3].getDoubleValue(),true};
            if(!std::isfinite(p.x)||!std::isfinite(p.a)||!std::isfinite(p.b)||(!data.empty()&&p.x<=data.back().x))throw std::runtime_error("Invalid noise grid");
            data.push_back(p);
        }
        if(static_cast<int>(data.size())!=expected)throw std::runtime_error("Incomplete noise capture");
        points_=std::move(data);mode_=mode;repaint();
    }
    void setSummary(juce::String text){summary_=text;repaint();}
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void paint(juce::Graphics& g)override{
        using namespace juce;const Colour text(0xffa3aebc),trace(0xff68d7c1);
        g.fillAll(Colour(0xff20252d));g.setColour(text);g.setFont(12.f);
        auto r=getLocalBounds().withTrimmedLeft(64).withTrimmedRight(18).withTrimmedTop(42).withTrimmedBottom(38);
        if(r.getWidth()<50||r.getHeight()<40)return;
        if(!hasData()){g.drawText("Click Measure to capture noise",r,Justification::centred);return;}
        bool sweep=mode_==2,ratio=sweep&&view_==1;auto first=sweep?0u:1u;
        double xmin=points_[first].x,xmax=points_.back().x,lo=ratio?0:floor_,hi=ratio?120:0;
        auto val=[&](const Point& p){return view_==1?p.b:p.a;};
        for(std::size_t i=first;i<points_.size();++i){if(ratio&&!points_[i].valid)continue;hi=std::max(hi,val(points_[i]));if(ratio)lo=std::min(lo,val(points_[i]));}
        hi=std::ceil(hi/20)*20;if(hi<=lo)hi=lo+20;
        auto x=[&](double v){return r.getX()+static_cast<float>((sweep?(v-xmin)/(xmax-xmin):std::log(v/xmin)/std::log(xmax/xmin))*r.getWidth());};
        auto y=[&](double v){return r.getBottom()-static_cast<float>((std::clamp(v,lo,hi)-lo)/(hi-lo)*r.getHeight());};
        String title=mode_==0?"SILENT INPUT | AC OUTPUT":mode_==1?"DRIVEN | NONREPEATABLE SPECTRUM":"DRIVEN | NOISE VS INPUT LEVEL";
        g.drawText(title+" | "+(sweep?(ratio?"carrier / nonrepeatable (dB)":"nonrepeatable RMS (dBFS)"):(view_==1?"dBFS/bin":"dBFS/Hz")),8,0,getWidth()-16,20,Justification::centredLeft);
        g.drawText(summary_,8,20,getWidth()-16,18,Justification::centredLeft);
        g.setFont(10.f);
        for(int i=0;i<=6;++i){int py=r.getY()+r.getHeight()*i/6;g.setColour(Colour(0xff39424e));g.drawHorizontalLine(py,r.getX(),r.getRight());g.setColour(text);g.drawText(String(hi-(hi-lo)*i/6,1),0,py-7,58,14,Justification::centredRight);}
        auto tick=[&](double hz,String label){if(hz<xmin||hz>xmax)return;int px=static_cast<int>(x(hz));g.setColour(Colour(0xff39424e));g.drawVerticalLine(px,r.getY(),r.getBottom());g.setColour(text);g.drawText(label,px-26,r.getBottom()+4,52,14,Justification::centred);};
        if(sweep){for(int db=-60;db<=0;db+=10)tick(db,String(db));}
        else for(double hz:{1.,2.,5.,10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.,50000.,100000.})tick(hz,hz>=1000?String(hz/1000,0)+"k":String(hz,0));
        Path path;bool started=false;for(std::size_t i=first;i<points_.size();++i){auto p=points_[i];if(ratio&&!p.valid){started=false;continue;}if(!started){path.startNewSubPath(x(p.x),y(val(p)));started=true;}else path.lineTo(x(p.x),y(val(p)));}
        g.setColour(trace);g.strokePath(path,PathStrokeType(1.2f));
        g.setColour(text);g.drawText(sweep?"Input peak (dBFS)":"Frequency (Hz) | DC reported separately; FFT bin power is PSD x bin width",r.withY(r.getBottom()+19).withHeight(15),Justification::centred);
        if(r.contains(cursor_)){auto fraction=(cursor_.x-r.getX())/double(r.getWidth());auto target=sweep?xmin+fraction*(xmax-xmin):xmin*std::pow(xmax/xmin,fraction);auto it=std::lower_bound(points_.begin()+first,points_.end(),target,[](auto p,double v){return p.x<v;});if(it==points_.end())--it;if(it!=points_.begin()+first&&std::abs((it-1)->x-target)<std::abs(it->x-target))--it;
            auto label=r.withHeight(20).withWidth(std::min(530,r.getWidth()));g.setColour(Colour(0xff14171c));g.fillRect(label);g.setColour(Colours::white);g.drawText(String(it->x,2)+(sweep?" dBFS input | ":" Hz | ")+(ratio&&!it->valid?String("N/A"):String(val(*it),2)+(ratio?" dB":sweep?" dBFS":view_==1?" dBFS/bin":" dBFS/Hz")),label.reduced(4,0),Justification::centredLeft);}
    }
};
}
