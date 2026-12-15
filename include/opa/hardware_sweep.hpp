// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opa/hardware_batch.hpp"
#include "opa/hardware_hammerstein.hpp"
#include "opa/probe_measurement.hpp"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <optional>
#include <mutex>
#include <thread>
namespace opa {
struct HardwareSweepRequest {std::vector<double> left,right;};
struct HardwareSweepResult {bool ok=false;std::string output,error;};
inline bool isHardwareSweep(const ProbeSettings& s){return s.hammerstein||s.sweep||s.frequencySweep||s.distortionMap||s.imdSweep||s.imdFrequencySweep||s.imdMap||s.imdPairMap||(s.noise&&s.noiseMode==2);}
inline std::size_t hardwareSweepPoints(const ProbeSettings& s){
    if(s.hammerstein)return hardwareHammersteinPoints;
    if(s.distortionMap&&(s.mapHigh>-12||s.mapLow>=s.mapHigh||s.mapStep<1||(s.mapHigh-s.mapLow)%s.mapStep))throw std::invalid_argument("Invalid hardware map grid or unsafe level");
    if(s.frequencySweep||s.distortionMap){auto n=harmonicFrequencyBins(s.spec,s.fftSize,s.frequencyStart,s.frequencyStop,s.frequencyDivisions).size();return s.distortionMap?n*static_cast<std::size_t>((s.mapHigh-s.mapLow)/s.mapStep+1):n*(s.frequencyBasis?2:1);}
    if(s.imdSweep||s.imdFrequencySweep||s.imdMap||s.imdPairMap)return ImdSweepJob(s,-12).size();
    if(s.sweep)return 10;
    if(s.noise&&s.noiseMode==2)return 5;
    throw std::invalid_argument("Not a segmented hardware sweep");
}
// One worker owns the analysis; the message thread owns the interface and
// exchanges one bounded point at a time. No audio callback waits or allocates.
class HardwareSweepTask {
    std::mutex mutex_;std::condition_variable cv_;
    std::optional<HardwareSweepRequest> request_,returned_;
    std::optional<HardwareSweepResult> result_;
    bool cancelled_=false;std::string reason_;
    std::thread worker_;
    std::atomic<std::size_t> completed_{0};
    std::size_t total_=0;
    static constexpr std::size_t maxFrames=3000000;
    void check(){std::lock_guard lock(mutex_);if(cancelled_)throw std::runtime_error(reason_);}
public:
    HardwareSweepTask(ProbeSettings s,bool stereo):total_(hardwareSweepPoints(s)){
        if(!total_||total_>3000||(s.distortionMap&&(s.mapHigh>-12||s.mapLow>=s.mapHigh||s.mapStep<1||(s.mapHigh-s.mapLow)%s.mapStep)))throw std::invalid_argument("Invalid hardware sweep grid or unsafe map level");
        worker_=std::thread([this,s,stereo]{
            HardwareSweepResult result;
            try{
                HardwareBatch placeholder(s.spec,stereo);std::ostringstream out;out.imbue(std::locale::classic());
                std::uint64_t totalFrames=0;
                MeasurementRunner runner=[&](const MeasurementPoint& point){
                    check();HardwareBatch planner(s.spec,stereo);point(planner);
                    auto left=planner.takePlan();auto right=stereo?planner.takeRightPlan():std::vector<double>{};
                    if(left.empty()||left.size()>maxFrames||totalFrames+left.size()>static_cast<std::uint64_t>(s.spec.sampleRate*7200))throw std::runtime_error("Hardware sweep exceeds two hours of planned audio; reduce grid or FFT");
                    totalFrames+=left.size();
                    {std::lock_guard lock(mutex_);if(cancelled_)throw std::runtime_error(reason_);request_=HardwareSweepRequest{left,right};}
                    HardwareSweepRequest captured;
                    {std::unique_lock lock(mutex_);cv_.wait(lock,[&]{return cancelled_||returned_.has_value();});if(cancelled_)throw std::runtime_error(reason_);captured=std::move(*returned_);returned_.reset();}
                    ++completed_;
                    if(stereo){HardwareBatch replay(s.spec,left,captured.left,right,captured.right);point(replay);replay.verify();}
                    else{HardwareBatch replay(s.spec,left,captured.left);point(replay);replay.verify();}
                    check();
                };
                if(s.hammerstein)emitHardwareHammerstein(placeholder,s.spec,s.peak,s.fftSize,out,runner);
                else emitMeasurement(placeholder,false,s,out,&runner,-12);
                check();
                result.output=out.str();if(result.output.size()>32*1024*1024)throw std::runtime_error("Hardware sweep output exceeds display limit");result.ok=true;
            }catch(const std::exception& e){result.ok=false;result.output.clear();result.error=e.what();}
            {std::lock_guard lock(mutex_);result_=std::move(result);}
        });
    }
    ~HardwareSweepTask(){cancel("Hardware sweep closed");if(worker_.joinable())worker_.join();}
    HardwareSweepTask(const HardwareSweepTask&)=delete;
    std::size_t total()const{return total_;}
    std::size_t completed()const{return completed_.load();}
    std::optional<HardwareSweepRequest> takeRequest(){std::lock_guard lock(mutex_);if(cancelled_||!request_)return {};auto v=std::move(request_);request_.reset();return v;}
    void provide(HardwareSweepRequest r){{std::lock_guard lock(mutex_);if(cancelled_)return;returned_=std::move(r);}cv_.notify_one();}
    void cancel(std::string reason){{std::lock_guard lock(mutex_);if(!cancelled_){cancelled_=true;reason_=std::move(reason);}request_.reset();}cv_.notify_one();}
    std::optional<HardwareSweepResult> takeResult(){std::lock_guard lock(mutex_);auto v=std::move(result_);result_.reset();return v;}
};
}
