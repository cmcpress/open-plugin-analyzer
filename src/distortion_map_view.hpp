// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include "opa/distortion_map.hpp"
namespace opa {
class DistortionMapView final:public juce::Component{
    struct Cell{
        std::array<double,22> value;
        bool present=false;
        Cell(){value.fill(std::numeric_limits<double>::quiet_NaN());}
    };
    std::vector<double> freqs_;
    std::vector<Cell> cells_;
    int low_=0,high_=0,step_=1,rows_=0,channel_=0,metric_=0,floor_=-160,top_=0;
    juce::String title_="THD";
    juce::Point<int> cursor_{-1,-1};
    juce::Rectangle<int> graph()const{return getLocalBounds().withTrimmedLeft(60).withTrimmedRight(84).withTrimmedTop(25).withTrimmedBottom(42);}
    double u(std::size_t i)const{return std::log(freqs_[i]/freqs_.front())/std::log(freqs_.back()/freqs_.front());}
    double boundary(std::size_t i)const{return i==0?0:i==freqs_.size()?1:(u(i-1)+u(i))*.5;}
    juce::Colour colour(double db)const{
        if(!std::isfinite(db))return juce::Colour(0xff555b65);
        auto v=static_cast<float>(std::clamp((db-floor_)/double(top_-floor_),0.,1.));
        const juce::Colour a(0xff101c58),b(0xff176ed1),c(0xff26c8ae),d(0xfff4e84b),e(0xffe62920);
        if(v<.25f)return a.interpolatedWith(b,v*4);
        if(v<.5f)return b.interpolatedWith(c,v*4-1);
        if(v<.75f)return c.interpolatedWith(d,v*4-2);
        return d.interpolatedWith(e,v*4-3);
    }
public:
    void clear(){freqs_.clear();cells_.clear();rows_=0;repaint();}
    bool hasData()const{return !cells_.empty();}
    std::size_t count()const{return cells_.size();}
    void setDisplay(int metric,juce::String title,int floor,int top){metric_=std::clamp(metric,0,21);title_=title;floor_=std::min(floor,top-10);top_=top;repaint();}
    void load(const juce::String& raw){
        clear();
        int cols=0;bool ended=false,version=false;
        auto lines=juce::StringArray::fromLines(raw);
        for(auto& line:lines){
            auto key=line.upToFirstOccurrenceOf("=",false,false),val=line.fromFirstOccurrenceOf("=",false,false);
            if(key=="distortion_map_version")version=val=="1";
            else if(key=="distortion_map_end")ended=val=="1";
            else if(key=="distortion_map_columns")cols=val.getIntValue();
            else if(key=="distortion_map_rows")rows_=val.getIntValue();
            else if(key=="distortion_map_low_dbfs")low_=val.getIntValue();
            else if(key=="distortion_map_high_dbfs")high_=val.getIntValue();
            else if(key=="distortion_map_level_step")step_=val.getIntValue();
            else if(key=="distortion_map_channel")channel_=val.getIntValue();
            else if(key=="distortion_map_frequency"){
                auto p=juce::StringArray::fromTokens(val,",","");
                if(p.size()!=2||p[0].getIntValue()!=static_cast<int>(freqs_.size())||freqs_.size()>=distortionMapMaxCells)throw std::runtime_error("Invalid map frequency grid");
                auto hz=p[1].getDoubleValue();if(!std::isfinite(hz)||hz<=0||(!freqs_.empty()&&hz<=freqs_.back()))throw std::runtime_error("Invalid map frequency");
                freqs_.push_back(hz);
            }
        }
        if(!version||!ended||cols<2||rows_<2||rows_>101||cols!=static_cast<int>(freqs_.size())||static_cast<std::size_t>(cols)*rows_>distortionMapMaxCells||low_<-100||high_>0||low_>=high_||step_<1||step_>20||(high_-low_)%step_||rows_!=(high_-low_)/step_+1||channel_<0||channel_>4)throw std::runtime_error("Invalid map metadata");
        cells_.resize(static_cast<std::size_t>(cols)*rows_);
        auto ratioDb=[](double v){return 20*std::log10(std::max(1e-15,v));};
        for(auto& line:lines){
            auto key=line.upToFirstOccurrenceOf("=",false,false);
            if(key!="distortion_map_cell"&&key!="distortion_map_harmonic")continue;
            auto p=juce::StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
            if(p.size()!=(key=="distortion_map_cell"?9:8))throw std::runtime_error("Invalid map row");
            auto v=[&](int i){auto value=p[i].getDoubleValue();if(!std::isfinite(value))throw std::runtime_error("Invalid map number");return value;};
            auto db=p[0].getIntValue();auto hz=v(2);
            auto it=std::lower_bound(freqs_.begin(),freqs_.end(),hz);
            if(it==freqs_.end()||*it!=hz||db<low_||db>high_||(db-low_)%step_||p[1].getIntValue()!=channel_)throw std::runtime_error("Unexpected map cell coordinates");
            auto& cell=cells_[static_cast<std::size_t>((db-low_)/step_)*cols+(it-freqs_.begin())];
            if(key=="distortion_map_cell"){
                if(cell.present)throw std::runtime_error("Duplicate map cell");
                cell.present=true;if(v(6)!=0)cell.value[0]=ratioDb(v(4));if(v(7)!=0)cell.value[1]=ratioDb(v(5));cell.value[2]=v(3);
            }else{
                int order=p[3].getIntValue();if(order<2||order>20)throw std::runtime_error("Invalid harmonic order");
                if(v(7)!=0)cell.value[order+1]=v(6);
            }
        }
        for(auto& cell:cells_)if(!cell.present)throw std::runtime_error("Incomplete map grid");
        repaint();
    }
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void paint(juce::Graphics& g)override{
        using namespace juce;
        g.fillAll(Colour(0xff20252d));g.setColour(Colour(0xffa3aebc));g.setFont(12.f);
        auto r=graph();if(r.getWidth()<50||r.getHeight()<40)return;
        if(!hasData()){g.drawText("Click Measure to run the frequency x level map",r,Justification::centred);return;}
        const char* names[]={"Mono / legacy","Left","Right","Mid","Side"};
        g.drawText(title_+(metric_==2?" (dB gain)":" (dB relative to fundamental)")+" | "+names[channel_]+" | "+String(static_cast<int>(freqs_.size()))+" x "+String(rows_),10,0,getWidth()-20,23,Justification::centredLeft);
        auto n=freqs_.size();auto ch=r.getHeight()/static_cast<float>(rows_);
        for(int row=0;row<rows_;++row)for(std::size_t col=0;col<n;++col){
            float x=r.getX()+r.getWidth()*static_cast<float>(boundary(col)),x2=r.getX()+r.getWidth()*static_cast<float>(boundary(col+1));
            auto y=r.getBottom()-(row+1)*ch;
            auto v=cells_[static_cast<std::size_t>(row)*n+col].value[metric_];
            g.setColour(colour(v));g.fillRect(x,y,x2-x+.5f,ch+.5f);
            if(!std::isfinite(v)&&x2-x>5){g.setColour(Colour(0xff818895));g.drawLine(x,y,x2,y+ch,.7f);}
        }
        g.setColour(Colour(0xffb6c1ce));g.setFont(10.f);
        for(int i=0;i<rows_;++i){if(i!=rows_-1&&i%std::max(1,rows_/6))continue;auto y=r.getBottom()-(i+.5f)*ch;g.drawText(String(low_+i*step_),0,static_cast<int>(y)-7,54,14,Justification::centredRight);}
        for(double hz:{1.,2.,5.,10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.,50000.,100000.})if(hz>=freqs_.front()&&hz<=freqs_.back()){
            int x=r.getX()+static_cast<int>(r.getWidth()*std::log(hz/freqs_.front())/std::log(freqs_.back()/freqs_.front()));
            g.drawVerticalLine(x,r.getBottom(),r.getBottom()+4);g.drawText(hz>=1000?String(hz/1000,0)+"k":String(hz,0),x-25,r.getBottom()+4,50,14,Justification::centred);
        }
        auto bar=r.withX(r.getRight()+10).withWidth(13);
        for(int y=0;y<bar.getHeight();++y){g.setColour(colour(top_-(top_-floor_)*y/double(std::max(1,bar.getHeight()-1))));g.drawHorizontalLine(bar.getY()+y,bar.getX(),bar.getRight());}
        g.setColour(Colour(0xffb6c1ce));for(int i=0;i<=4;++i)g.drawText(String(top_-(top_-floor_)*i/4)+" dB",bar.getRight()+4,bar.getY()+i*bar.getHeight()/4-7,55,14,Justification::centredLeft);
        g.drawText("Input frequency (Hz) | vertical: input peak dBFS | gray: unavailable",r.withY(r.getBottom()+20).withHeight(16),Justification::centred);
        if(r.contains(cursor_)){
            double x=(cursor_.x-r.getX())/double(r.getWidth());
            auto col=std::size_t(0);while(col+1<n&&x>=boundary(col+1))++col;
            int row=std::clamp(static_cast<int>((r.getBottom()-cursor_.y)/ch),0,rows_-1);
            auto value=cells_[static_cast<std::size_t>(row)*n+col].value[metric_];
            auto info=String(freqs_[col],2)+" Hz | input "+String(low_+row*step_)+" dBFS | "+title_+": "+(std::isfinite(value)?String(value,2)+" dB":String("N/A"));
            auto label=r.withHeight(20).withWidth(std::min(520,r.getWidth()));g.setColour(Colour(0xff14171c).withAlpha(.95f));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);
        }
    }
};
}
