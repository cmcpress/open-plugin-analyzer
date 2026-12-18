// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/deep_inspector.hpp"
#include <juce_gui_basics/juce_gui_basics.h>
#include <optional>
#include <thread>

namespace {
class DeepInspectorScatter final:public juce::Component{
    std::vector<std::pair<double,double>> data;
    juce::String xName,yName;
public:
    void set(std::vector<std::pair<double,double>> values,juce::String x,juce::String y){data=std::move(values);xName=x;yName=y;repaint();}
    void paint(juce::Graphics& g)override{
        g.fillAll(juce::Colour(0xff20252d));g.setColour(juce::Colour(0xffe0e5eb));g.setFont(12.f);
        auto r=getLocalBounds().reduced(8);
        auto top=r.removeFromTop(20);g.drawText(yName+" vs "+xName+" | "+juce::String(static_cast<int>(data.size()))+" points shown (linear axes, max 2000)",top,juce::Justification::centredLeft,true);
        if(data.empty()){g.drawText("Select numeric X and Y columns",r,juce::Justification::centred);return;}
        auto bottom=r.removeFromBottom(18);auto left=r.removeFromLeft(75);r.removeFromRight(10);
        if(r.getWidth()<10||r.getHeight()<10)return;
        double x0=data.front().first,x1=x0,y0=data.front().second,y1=y0;
        for(auto [x,y]:data){x0=std::min(x0,x);x1=std::max(x1,x);y0=std::min(y0,y);y1=std::max(y1,y);}
        if(x1==x0){auto pad=std::max(.5,std::abs(x0)*.01);x0-=pad;x1+=pad;}if(y1==y0){auto pad=std::max(.5,std::abs(y0)*.01);y0-=pad;y1+=pad;}
        auto format=[](double v){std::ostringstream out;out.imbue(std::locale::classic());out<<std::setprecision(5)<<v;return juce::String::fromUTF8(out.str().c_str());};
        g.setColour(juce::Colour(0xff46515e));g.drawRect(r);
        for(int i=1;i<4;++i){g.drawHorizontalLine(r.getY()+i*r.getHeight()/4,float(r.getX()),float(r.getRight()));g.drawVerticalLine(r.getX()+i*r.getWidth()/4,float(r.getY()),float(r.getBottom()));}
        g.setColour(juce::Colour(0xffa3aebc));g.drawText(format(y1),left.removeFromTop(16),juce::Justification::centredRight);g.drawText(format(y0),left.removeFromBottom(16),juce::Justification::centredRight);
        g.drawText(format(x0),bottom.removeFromLeft(140),juce::Justification::centredLeft);g.drawText(format(x1),bottom.removeFromRight(120),juce::Justification::centredRight);
        g.setColour(juce::Colour(0xff55d6b7));
        for(auto [x,y]:data){auto px=r.getX()+float((x-x0)/(x1-x0))*r.getWidth(),py=r.getBottom()-float((y-y0)/(y1-y0))*r.getHeight();g.fillEllipse(px-2.f,py-2.f,4.f,4.f);}
    }
};
class DeepInspectorPanel final:public juce::Component,private juce::TableListBoxModel{
    juce::TextButton openA{"Open capture A..."},openB{"Open capture B..."},verify{"Verify setting"},compare{"Compare A / B"},saveComparison{"Save comparison"};
    juce::Label pathA,pathB,summary,notice;
    juce::ComboBox source,point,files,xAxis,yAxis;
    juce::ToggleButton showPlot{"Plot numeric columns"};
    DeepInspectorScatter plot;
    juce::TableListBox table{"Dataset measurement table",nullptr};
    juce::TextEditor issues;
    std::optional<opa::InspectorDataset> a,b;
    opa::InspectorTable visible;
    std::vector<std::string> choices;
    std::vector<std::size_t> pointIds;
    std::unique_ptr<juce::FileChooser> chooser;
    std::thread worker;
    bool working=false,comparison=false;
    static juce::String str(const std::string& s){return juce::String::fromUTF8(s.c_str());}
    static juce::Colour background(){return juce::Colour(0xff14171c);}
    const opa::InspectorDataset* selected()const{return source.getSelectedId()==2?(b?&*b:nullptr):(a?&*a:nullptr);}
    std::size_t selectedPoint()const{
        const auto i=point.getSelectedItemIndex();return i>=0&&static_cast<std::size_t>(i)<pointIds.size()?pointIds[i]:0;
    }
    std::string selectedFile()const{
        auto i=files.getSelectedItemIndex();return i>=0&&static_cast<std::size_t>(i)<choices.size()?choices[i]:"";
    }
    void buttons(){
        openA.setEnabled(!working);openB.setEnabled(!working);source.setEnabled(!working);point.setEnabled(!working);files.setEnabled(!working);
        verify.setEnabled(!working&&selected()&&selectedPoint()>0);
        compare.setEnabled(!working&&a&&b&&source.getSelectedId()==1&&!selectedFile().empty());saveComparison.setEnabled(!working&&comparison);
    }
    void setTable(opa::InspectorTable data){
        visible=std::move(data);auto& header=table.getHeader();header.removeAllColumns();
        for(std::size_t i=0;i<visible.columns.size();++i){
            auto title=str(visible.columns[i]);int width=std::clamp(title.length()*8+22,115,360);
            // Path/argument cells need room, while all columns can be resized.
            if(title.containsIgnoreCase("directory")||title.containsIgnoreCase("file")||title=="value"||title=="arguments")width=300;
            header.addColumn(title,static_cast<int>(i+1),width,65,900);
        }
        table.updateContent();table.repaint();xAxis.clear(juce::dontSendNotification);yAxis.clear(juce::dontSendNotification);
        int xi=0,yi=0;
        for(std::size_t i=0;i<visible.columns.size();++i){
            bool numeric=false,invalid=false;for(std::size_t j=0;j<std::min<std::size_t>(visible.rows.size(),32);++j){
                auto& v=visible.rows[j][i];if(v.empty())continue;
                if(!opa::csvNumber(v)){invalid=true;break;}numeric=true;
            }
            if(numeric&&!invalid){const auto id=static_cast<int>(i+1);xAxis.addItem(str(visible.columns[i]),id);yAxis.addItem(str(visible.columns[i]),id);
                if(!xi)xi=id;else if(!yi)yi=id;
                if(visible.columns[i]=="frequency_hz"||visible.columns[i]=="input_peak_dbfs"||visible.columns[i]=="input_midpoint_dbfs"||visible.columns[i]=="time_ms")xi=id;
                if(visible.columns[i]=="magnitude_db"||visible.columns[i]=="output_fundamental_dbfs"||visible.columns[i]=="effective_ratio_or_zero"||visible.columns[i]=="B_minus_A")yi=id;
            }
        }
        xAxis.setSelectedId(xi,juce::dontSendNotification);yAxis.setSelectedId(yi,juce::dontSendNotification);updatePlot();
    }
    void updatePlot(){
        auto x=xAxis.getSelectedId(),y=yAxis.getSelectedId();std::vector<std::pair<double,double>> data;
        if(x>0&&y>0&&static_cast<std::size_t>(x)<=visible.columns.size()&&static_cast<std::size_t>(y)<=visible.columns.size()){
            auto yName=visible.columns[y-1];data.reserve(std::min<std::size_t>(visible.rows.size(),2000));
            const auto stride=std::max<std::size_t>(1,(visible.rows.size()+1999)/2000);
            for(std::size_t i=0;i<visible.rows.size();i+=stride){
                auto& row=visible.rows[i];
                if(visible.get(row,"valid_both","1")!="1"||(yName=="effective_ratio_or_zero"&&visible.get(row,"ratio_valid","1")!="1"))continue;
                if(opa::csvNumber(row[x-1])&&opa::csvNumber(row[y-1])){
                    auto xx=opa::deepNumber(row[x-1]),yy=opa::deepNumber(row[y-1]);
                    if(std::abs(xx)<1e100&&std::abs(yy)<1e100)data.emplace_back(xx,yy);
                }
            }
            plot.set(std::move(data),str(visible.columns[x-1]),str(yName));
        }else plot.set({}, {}, {});
    }
    int getNumRows()override{return static_cast<int>(visible.rows.size());}
    void paintRowBackground(juce::Graphics& g,int row,int width,int height,bool selectedRow)override{
        g.fillAll(selectedRow?juce::Colour(0xff36534f):row%2?juce::Colour(0xff20252d):background());
    }
    void paintCell(juce::Graphics& g,int row,int column,int width,int height,bool)override{
        if(row<0||static_cast<std::size_t>(row)>=visible.rows.size()||column<1||static_cast<std::size_t>(column)>visible.columns.size())return;
        g.setColour(juce::Colour(0xffe0e5eb));g.setFont(13.f);
        g.drawText(str(visible.rows[row][column-1]),5,0,width-10,height,juce::Justification::centredLeft,true);
    }
    void refresh(){
        comparison=false;point.clear(juce::dontSendNotification);pointIds.clear();files.clear(juce::dontSendNotification);choices.clear();
        auto* d=selected();if(!d){summary.setText("Open a capture manifest to inspect its files",juce::dontSendNotification);issues.clear();setTable({});buttons();return;}
        auto status=d->structurallyComplete()?"COMPLETE marker / structural checks passed":d->completeMarker?"COMPLETE marker / review required":"INCOMPLETE capture";
        summary.setText(str(d->meta("plugin_name"))+" | "+str(d->meta("application_version"))+" | "+juce::String(static_cast<int>(d->rate))+" Hz / "+juce::String(static_cast<int>(d->block))+" samples | "+status,juce::dontSendNotification);
        juce::String info=juce::String(static_cast<int>(d->points.size()))+"/"+juce::String(static_cast<int>(d->expected))+" indexed settings; "+juce::String(static_cast<int>(d->captures.rows.size()))+"/"+juce::String(static_cast<int>(d->expectedPairs))+" indexed WAV pairs; "+juce::String(static_cast<int>(d->jobs.size()))+" analysis records. "+(d->checkpointed?"Setting fingerprints available (verify explicitly).":"No setting fingerprints; structural checks only.");
        for(auto& issue:d->issues)info+="\n"+str(issue);
        issues.setText(info,false);
        std::set<std::size_t> all=d->points;for(auto& j:d->jobs)all.insert(j.point);
        for(auto p:all){pointIds.push_back(p);point.addItem("Setting "+juce::String(static_cast<int>(p)),static_cast<int>(pointIds.size()));}
        if(!pointIds.empty())point.setSelectedId(1,juce::dontSendNotification);
        refreshFiles();buttons();
    }
    void refreshFiles(){
        comparison=false;files.clear(juce::dontSendNotification);choices.clear();
        if(auto* d=selected()){
            choices=opa::inspectorFiles(*d,selectedPoint());
            for(std::size_t i=0;i<choices.size();++i)files.addItem(str(choices[i]),static_cast<int>(i+1));
            if(!choices.empty())files.setSelectedId(1,juce::dontSendNotification);
        }
        loadTable();
    }
    void loadTable(){
        comparison=false;
        try{
            auto* d=selected();auto rel=selectedFile();if(!d||rel.empty()){setTable({});return;}
            auto data=opa::inspectorRead(d->root,rel,true,2000);
            auto count=static_cast<int>(data.rows.size());auto truncated=data.truncated;
            setTable(std::move(data));
            notice.setText(juce::String(count)+(truncated?" rows shown (preview limit); original file unchanged.":" rows. Original file unchanged."),juce::dontSendNotification);
        }catch(const std::exception& e){setTable({});notice.setText("Read failed: "+str(e.what()),juce::dontSendNotification);}
        buttons();
    }
    void choose(bool second){
        if(working)return;
        chooser=std::make_unique<juce::FileChooser>(second?"Select capture B manifest.csv":"Select capture A manifest.csv",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),"manifest.csv");
        chooser->launchAsync(juce::FileBrowserComponent::openMode|juce::FileBrowserComponent::canSelectFiles,
            [safe=juce::Component::SafePointer<DeepInspectorPanel>(this),second](const juce::FileChooser& fc){
                auto* self=safe.getComponent();if(!self)return;auto result=fc.getResult();if(result==juce::File{})return;
                if(result.getFileName()!="manifest.csv"){self->notice.setText("Select the capture's manifest.csv",juce::dontSendNotification);return;}
                self->openDataset(result.getParentDirectory(),second);
            });
    }
    void startVerification(){
        auto* d=selected();auto p=selectedPoint();if(!d||!p||working)return;
        auto copy=*d;
        if(worker.joinable())worker.join();working=true;buttons();notice.setText("Checking committed setting files...",juce::dontSendNotification);
        auto safe=juce::Component::SafePointer<DeepInspectorPanel>(this);
        worker=std::thread([safe,copy=std::move(copy),p]{
            std::string message;
            try{message=opa::inspectorVerifyPoint(copy,p);}catch(const std::exception& e){message=std::string("Verification failed: ")+e.what();}
            juce::MessageManager::callAsync([safe,message=std::move(message)]{
                if(auto* v=safe.getComponent()){v->working=false;v->notice.setText(str(message),juce::dontSendNotification);v->buttons();}
            });
        });
    }
    void exportComparison(){
        if(!comparison||working||!a||!b)return;
        // Capture the current table, not a later selection. The source
        // dataset folders must remain read-only even when chosen accidentally.
        auto snapshot=visible;
        auto rootA=a->root,rootB=b->root;
        chooser=std::make_unique<juce::FileChooser>("Save comparison CSV outside the source datasets",juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("OPA-comparison.csv"),"*.csv");
        chooser->launchAsync(juce::FileBrowserComponent::saveMode|juce::FileBrowserComponent::canSelectFiles|juce::FileBrowserComponent::warnAboutOverwriting,
            [safe=juce::Component::SafePointer<DeepInspectorPanel>(this),snapshot=std::move(snapshot),rootA,rootB](const juce::FileChooser& fc){
                auto* v=safe.getComponent();if(!v)return;auto f=fc.getResult();if(f==juce::File{})return;
                if(!f.hasFileExtension("csv"))f=f.withFileExtension("csv");
                try{
                    auto dest=std::filesystem::weakly_canonical(std::filesystem::u8path(f.getFullPathName().toStdString()));
                    if(dest==rootA||dest==rootB||opa::inspectorInside(rootA,dest)||opa::inspectorInside(rootB,dest))throw std::runtime_error("Choose a location outside both datasets");
                    std::ostringstream out;auto row=[&](const opa::InspectorRow& r){for(std::size_t i=0;i<r.size();++i){if(i)out<<',';out<<(opa::csvNumber(r[i])||r[i].empty()?r[i]:opa::csvCell(r[i]));}out<<"\r\n";};
                    row(snapshot.columns);for(auto& r:snapshot.rows)row(r);
                    if(!f.replaceWithText(str(out.str()),false,false,"\r\n"))throw std::runtime_error("Cannot save comparison");
                    v->notice.setText("Comparison CSV saved",juce::dontSendNotification);
                }catch(const std::exception& e){v->notice.setText("Save failed: "+str(e.what()),juce::dontSendNotification);}
            });
    }
    void startComparison(){
        if(!a||!b||working||source.getSelectedId()!=1)return;
        auto x=*a,y=*b;auto rel=selectedFile();if(worker.joinable())worker.join();working=true;buttons();
        notice.setText("Matching settings and verifying selected files...",juce::dontSendNotification);
        auto safe=juce::Component::SafePointer<DeepInspectorPanel>(this);
        worker=std::thread([safe,x=std::move(x),y=std::move(y),rel=std::move(rel)]{
            std::optional<opa::InspectorComparison> result;std::string error;
            try{result=opa::inspectorCompare(x,y,rel);}catch(const std::exception& e){error=e.what();}
            juce::MessageManager::callAsync([safe,result=std::move(result),error=std::move(error)]()mutable{
                if(auto* v=safe.getComponent()){
                    v->working=false;
                    if(result){v->comparison=true;v->setTable(std::move(result->table));v->notice.setText(str(result->note),juce::dontSendNotification);}
                    else v->notice.setText("Comparison unavailable: "+str(error),juce::dontSendNotification);
                    v->buttons();
                }
            });
        });
    }
public:
    DeepInspectorPanel(){
        for(auto* c:std::initializer_list<juce::Component*>{&openA,&openB,&verify,&compare,&saveComparison,&pathA,&pathB,&summary,&notice,&source,&point,&files,&table,&issues,&showPlot,&xAxis,&yAxis,&plot})addAndMakeVisible(c);
        for(auto* l:{&pathA,&pathB,&summary,&notice})l->setColour(juce::Label::textColourId,juce::Colour(0xffe0e5eb));
        pathA.setText("A: no capture",juce::dontSendNotification);pathB.setText("B: no capture",juce::dontSendNotification);
        source.addItem("Capture A",1);source.addItem("Capture B",2);source.setSelectedId(1,juce::dontSendNotification);
        openA.onClick=[this]{choose(false);};openB.onClick=[this]{choose(true);};
        source.onChange=[this]{refresh();};point.onChange=[this]{refreshFiles();};files.onChange=[this]{loadTable();};
        verify.onClick=[this]{startVerification();};compare.onClick=[this]{startComparison();};saveComparison.onClick=[this]{exportComparison();};
        showPlot.onClick=[this]{resized();};xAxis.onChange=[this]{updatePlot();};yAxis.onChange=[this]{updatePlot();};
        issues.setMultiLine(true,false);issues.setReadOnly(true);issues.setScrollbarsShown(true);issues.setColour(juce::TextEditor::backgroundColourId,juce::Colour(0xff20252d));
        table.setModel(this);table.setColour(juce::ListBox::backgroundColourId,background());table.setRowHeight(24);
        refresh();
    }
    ~DeepInspectorPanel()override{table.setModel(nullptr);if(worker.joinable())worker.join();}
    bool openDataset(const juce::File& folder,bool second){
        if(working)return false;
        try{
            auto data=opa::inspectDataset(std::filesystem::u8path(folder.getFullPathName().toStdString()));
            if(second){b=std::move(data);pathB.setText("B: "+folder.getFullPathName(),juce::dontSendNotification);}
            else{a=std::move(data);pathA.setText("A: "+folder.getFullPathName(),juce::dontSendNotification);}
            source.setSelectedId(second?2:1,juce::dontSendNotification);refresh();return true;
        }catch(const std::exception& e){notice.setText("Open failed: "+str(e.what()),juce::dontSendNotification);return false;}
    }
    void paint(juce::Graphics& g)override{g.fillAll(background());}
    void resized()override{
        auto r=getLocalBounds().reduced(12);
        auto first=r.removeFromTop(34);openA.setBounds(first.removeFromLeft(160).reduced(2));pathA.setBounds(first);
        auto second=r.removeFromTop(34);openB.setBounds(second.removeFromLeft(160).reduced(2));pathB.setBounds(second);
        summary.setBounds(r.removeFromTop(30));
        issues.setBounds(r.removeFromTop(68).reduced(2));
        auto controls=r.removeFromTop(34);source.setBounds(controls.removeFromLeft(110).reduced(2));point.setBounds(controls.removeFromLeft(120).reduced(2));
        verify.setBounds(controls.removeFromRight(125).reduced(2));compare.setBounds(controls.removeFromRight(145).reduced(2));files.setBounds(controls.reduced(2));
        notice.setBounds(r.removeFromBottom(48));
        auto plotControls=r.removeFromTop(30);showPlot.setBounds(plotControls.removeFromLeft(170).reduced(2));saveComparison.setBounds(plotControls.removeFromRight(145).reduced(2));
        xAxis.setBounds(plotControls.removeFromLeft(plotControls.getWidth()/2).reduced(2));yAxis.setBounds(plotControls.reduced(2));
        bool shown=showPlot.getToggleState();xAxis.setVisible(shown);yAxis.setVisible(shown);plot.setVisible(shown);
        if(shown)plot.setBounds(r.removeFromBottom(r.getHeight()/2).reduced(2));
        table.setBounds(r.reduced(2));
    }
};
class DeepInspectorWindow final:public juce::DocumentWindow{
public:
    DeepInspectorWindow():DocumentWindow("Deep Capture inspector",juce::Colour(0xff14171c),DocumentWindow::closeButton){
        setUsingNativeTitleBar(true);setContentOwned(new DeepInspectorPanel(),true);setResizable(true,false);
        setResizeLimits(760,450,1800,1300);centreWithSize(1050,680);setVisible(true);
    }
    void closeButtonPressed()override{setVisible(false);}
    DeepInspectorPanel& view(){return *static_cast<DeepInspectorPanel*>(getContentComponent());}
};
}
