// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <algorithm>
#include <cmath>
#include <vector>
#include <stdexcept>
namespace opa {
class ImdPairView final:public juce::Component{
    struct Cell{int state=0,reason=0,n2=0,n3=0,products=0,excluded=0;double low=0,high=0;std::array<double,3> ratio{};};
    std::vector<double> axis_;
    std::vector<Cell> cells_;
    int mode_=0,floor_=-140,top_=0,completed_=0;
    juce::Point<int> cursor_{-1,-1};
    juce::Rectangle<int> graph()const{return getLocalBounds().withTrimmedLeft(65).withTrimmedRight(86).withTrimmedTop(28).withTrimmedBottom(45);}
    double u(int i)const{return std::log(axis_[i]/axis_.front())/std::log(axis_.back()/axis_.front());}
    double boundary(int i)const{return i==0?0:i==static_cast<int>(axis_.size())?1:(u(i-1)+u(i))*.5;}
    double db(double v)const{return 20*std::log10(std::max(1e-15,v));}
    bool available(const Cell& c)const{return c.state==1&&(mode_==0?c.products>0:mode_==1?c.n2>0:c.n3>0);}
    juce::Colour colour(double value)const{
        auto v=static_cast<float>(std::clamp((value-floor_)/double(top_-floor_),0.,1.));
        const juce::Colour a(0xff101c58),b(0xff176ed1),c(0xff26c8ae),d(0xfff4e84b),e(0xffe62920);
        if(v<.25f)return a.interpolatedWith(b,v*4);
        if(v<.5f)return b.interpolatedWith(c,v*4-1);
        if(v<.75f)return c.interpolatedWith(d,v*4-2);
        return d.interpolatedWith(e,v*4-3);
    }
    const Cell& cell(int x,int y)const{return cells_[static_cast<std::size_t>(y)*axis_.size()+x];}
public:
    void clear(){axis_.clear();cells_.clear();completed_=0;repaint();}
    bool hasData()const{return !cells_.empty();}
    int completed()const{return completed_;}
    void setDisplay(int mode,int floor,int top){mode_=std::clamp(mode,0,2);floor_=std::min(floor,top-10);top_=top;repaint();}
    void load(const juce::String& raw){
        auto lines=juce::StringArray::fromLines(raw);std::vector<double> axis;int count=0,completed=0,expected=0,good=0,skipped=0,kind=0,partial=-1;bool ended=false;
        for(auto& line:lines){
            auto key=line.upToFirstOccurrenceOf("=",false,false),v=line.fromFirstOccurrenceOf("=",false,false);
            if(key=="imd_pair_axis_size")count=v.getIntValue();
            else if(key=="imd_sweep_kind")kind=v.getIntValue();
            else if(key=="imd_sweep_completed")completed=v.getIntValue();
            else if(key=="imd_sweep_points")expected=v.getIntValue();
            else if(key=="imd_sweep_valid")good=v.getIntValue();
            else if(key=="imd_sweep_skipped")skipped=v.getIntValue();
            else if(key=="imd_partial")partial=v.getIntValue();
            else if(key=="imd_end")ended=v=="1";
            else if(key=="imd_pair_axis"){
                auto p=juce::StringArray::fromTokens(v,",","");
                if(p.size()!=2||p[0].getIntValue()!=static_cast<int>(axis.size())||axis.size()>=45)throw std::runtime_error("Invalid pair axis");
                auto hz=p[1].getDoubleValue();if(!std::isfinite(hz)||hz<=0||(!axis.empty()&&hz<=axis.back()))throw std::runtime_error("Invalid pair frequency");axis.push_back(hz);
            }
        }
        if(kind!=4||count<2||count>45||count!=static_cast<int>(axis.size())||expected!=count*(count-1)/2||completed<0||completed>expected||good<0||skipped<0||good+skipped!=completed||(partial!=0&&partial!=1)||(!partial&&(!ended||completed!=expected)))throw std::runtime_error("Invalid pair map metadata");
        std::vector<Cell> cells(static_cast<std::size_t>(count)*count);int seen=0,valid=0;
        for(auto& line:lines){
            auto key=line.upToFirstOccurrenceOf("=",false,false);if(key!="imd_pair_cell"&&key!="imd_pair_skipped")continue;
            bool measured=key=="imd_pair_cell";
            auto p=juce::StringArray::fromTokens(line.fromFirstOccurrenceOf("=",false,false),",","");
            if(p.size()!=(measured?14:3))throw std::runtime_error("Invalid pair record");
            int x=p[0].getIntValue(),y=p[1].getIntValue();if(x<0||y<=x||y>=count)throw std::runtime_error("Invalid pair coordinates");
            auto& c=cells[static_cast<std::size_t>(y)*count+x];if(c.state)throw std::runtime_error("Duplicate pair record");++seen;
            if(measured){
                c.state=1;++valid;c.low=p[2].getDoubleValue();c.high=p[3].getDoubleValue();c.ratio={p[6].getDoubleValue(),p[4].getDoubleValue(),p[5].getDoubleValue()};
                c.n2=p[7].getIntValue();c.n3=p[8].getIntValue();c.products=p[9].getIntValue();c.excluded=p[10].getIntValue();
                if(!std::isfinite(c.low)||!std::isfinite(c.high)||c.low<=0||c.high<=c.low||c.n2<0||c.n3<0||c.products<1||c.n2+c.n3>c.products||c.excluded<0)throw std::runtime_error("Invalid pair metrics");
                for(auto v:c.ratio)if(!std::isfinite(v)||v<0)throw std::runtime_error("Invalid IMD ratio");
            }else{c.state=2;c.reason=p[2].getIntValue();if(c.reason<1||c.reason>4)throw std::runtime_error("Invalid skip code");}
        }
        if(seen!=completed||valid!=good)throw std::runtime_error("Incomplete pair snapshot");
        axis_=std::move(axis);cells_=std::move(cells);completed_=completed;repaint();
    }
    void mouseMove(const juce::MouseEvent& e)override{cursor_=e.getPosition();repaint();}
    void mouseExit(const juce::MouseEvent&)override{cursor_={-1,-1};repaint();}
    void paint(juce::Graphics& g)override{
        using namespace juce;
        g.fillAll(Colour(0xff20252d));g.setColour(Colour(0xffa3aebc));g.setFont(12.f);
        auto r=graph();if(r.getWidth()<50||r.getHeight()<40)return;
        if(!hasData()){g.drawText("Click Measure to capture independent frequency pairs",r,Justification::centred);return;}
        int n=static_cast<int>(axis_.size());const char* metrics[]={"TOTAL (orders 2-5)","SECOND ORDER","THIRD ORDER"};
        g.drawText(String("IMD ")+metrics[mode_]+" | "+String(completed_)+"/"+String(n*(n-1)/2)+" ordered pairs | dB relative to output carriers (RSS)",8,0,getWidth()-16,25,Justification::centredLeft);
        for(int y=0;y<n;++y)for(int x=0;x<n;++x){
            float left=r.getX()+r.getWidth()*static_cast<float>(boundary(x)),right=r.getX()+r.getWidth()*static_cast<float>(boundary(x+1));
            float top=r.getBottom()-r.getHeight()*static_cast<float>(boundary(y+1)),bottom=r.getBottom()-r.getHeight()*static_cast<float>(boundary(y));
            auto& c=cell(x,y);g.setColour(y<=x?Colour(0xff292d34):available(c)?colour(db(c.ratio[mode_])):c.state?Colour(0xff555b65):Colour(0xff353e4a));
            g.fillRect(left,top,right-left+.5f,bottom-top+.5f);
            if(y>x&&c.state&&!available(c)&&right-left>5&&bottom-top>3){g.setColour(Colour(0xff818895));g.drawLine(left,top,right,bottom,.6f);}
        }
        g.setColour(Colour(0xffb6c1ce));g.setFont(10.f);
        for(double hz:{1.,2.,5.,10.,20.,50.,100.,200.,500.,1000.,2000.,5000.,10000.,20000.,50000.,100000.})if(hz>=axis_.front()&&hz<=axis_.back()){
            double f=std::log(hz/axis_.front())/std::log(axis_.back()/axis_.front());int x=r.getX()+static_cast<int>(r.getWidth()*f),y=r.getBottom()-static_cast<int>(r.getHeight()*f);
            auto label=hz>=1000?String(hz/1000,0)+"k":String(hz,0);g.drawVerticalLine(x,r.getBottom(),r.getBottom()+4);g.drawText(label,x-25,r.getBottom()+4,50,14,Justification::centred);
            g.drawHorizontalLine(y,r.getX()-4,r.getX());g.drawText(label,0,y-7,59,14,Justification::centredRight);
        }
        auto bar=r.withX(r.getRight()+10).withWidth(13);
        for(int y=0;y<bar.getHeight();++y){g.setColour(colour(top_-(top_-floor_)*y/double(std::max(1,bar.getHeight()-1))));g.drawHorizontalLine(bar.getY()+y,bar.getX(),bar.getRight());}
        g.setColour(Colour(0xffb6c1ce));for(int i=0;i<=4;++i)g.drawText(String(top_-(top_-floor_)*i/4)+" dB",bar.getRight()+4,bar.getY()+i*bar.getHeight()/4-7,58,14,Justification::centredLeft);
        g.drawText("Lower tone (Hz) | vertical: higher tone (Hz) | gray: unavailable",r.withY(r.getBottom()+21).withHeight(16),Justification::centred);
        if(r.contains(cursor_)){
            double ux=(cursor_.x-r.getX())/double(r.getWidth()),uy=(r.getBottom()-cursor_.y)/double(r.getHeight());int x=0,y=0;while(x+1<n&&ux>=boundary(x+1))++x;while(y+1<n&&uy>=boundary(y+1))++y;
            auto& c=cell(x,y);String info=String(axis_[x],1)+" / "+String(axis_[y],1)+" Hz requested | ";
            if(y<=x)info+="not measured (ordered pairs only)";
            else if(c.state==0)info+="pending";
            else if(c.state==2){const char* reasons[]={"","unresolved bins","silent carriers","ambiguous products","invalid pair"};info+=reasons[c.reason];}
            else info+=String(c.low,1)+" / "+String(c.high,1)+" Hz actual | "+(available(c)?String(db(c.ratio[mode_]),2)+" dB":String("N/A"))+" | "+String(c.excluded)+" excluded";
            auto label=r.withHeight(20).withWidth(std::min(640,r.getWidth()));g.setColour(Colour(0xff14171c).withAlpha(.96f));g.fillRect(label);g.setColour(Colours::white);g.drawText(info,label.reduced(4,0),Justification::centredLeft);
        }
    }
};
}
