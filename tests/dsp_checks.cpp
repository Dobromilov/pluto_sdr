#include "live_dsp.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <stdexcept>

void require(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
int main(){
    try {
        std::mt19937 rng(24);std::normal_distribution<double> noise(0,0.004);
        for(bool qpsk:{false,true})for(std::size_t sps:{4u,10u}){
            const auto f=make_signal("Work - DOBROMILOV",qpsk,sps);
            require(f.bits.size()==136,"136 source bits");
            require(f.symbols.size()==(qpsk?68:136),"mapper symbol count");
            for(std::size_t i=0;i<f.symbols.size();++i)for(std::size_t j=0;j<sps;++j)
                require(std::abs(f.shaped[i*sps+j]-f.symbols[i])<1e-12,"rectangular TX pulse");
            std::vector<IQ> capture(6000);
            for(std::size_t i=0;i<capture.size();++i)capture[i]=IQ(noise(rng),noise(rng));
            constexpr std::size_t start=317;
            const double fs=2e6,cfo=850;
            for(std::size_t i=0;i<f.samples.size();++i)
                capture[start+i]+=f.samples[i]*std::polar(0.45,0.7+2*3.141592653589793*cfo*double(start+i)/fs);
            auto decoded=decode_window(capture,f,fs);
            require(decoded.found,"packet found with noise + CFO + phase");
            require(decoded.start==start,"correct packet boundary");
            require(decoded.bit_errors==0,"zero recovered bit errors");
            require(decoded.text==f.text,"recovered message");
            require(std::abs(decoded.frequency_hz-cfo)<100,"CFO estimate");
            std::cout<<(qpsk?"QPSK":"BPSK")<<" SPS="<<sps<<": score="<<decoded.score<<", CFO="<<decoded.frequency_hz<<", BER=0/136\n";
        }
        const auto frame=make_signal("Work - DOBROMILOV",false,4);
        require(!decode_window(std::vector<IQ>(3000),frame,2e6).found,"silence must not lock");
        std::vector<IQ> input(12000);
        for(std::size_t i=0;i<input.size();++i)input[i]=IQ(std::sin(double(i)*0.1),std::cos(double(i)*0.12));
        TimingRecovery whole(4),chunked(4);std::vector<IQ> matched1,matched2;
        const auto expected=whole.process(input,matched1);
        std::vector<IQ> actual,all_matched;
        for(std::size_t i=0;i<input.size();i+=137){
            const auto end=std::min(i+137,input.size());
            std::vector<IQ> chunk(input.begin()+static_cast<std::ptrdiff_t>(i),input.begin()+static_cast<std::ptrdiff_t>(end));
            auto out=chunked.process(chunk,matched2);actual.insert(actual.end(),out.symbols.begin(),out.symbols.end());
            all_matched.insert(all_matched.end(),matched2.begin(),matched2.end());
        }
        require(actual.size()==expected.symbols.size(),"Gardner symbol count across chunk boundaries");
        for(std::size_t i=0;i<actual.size();++i)require(std::abs(actual[i]-expected.symbols[i])<1e-9,"Gardner state continuity");
        require(all_matched==matched1,"matched-filter state continuity");
        constexpr int l=10;
        std::vector<IQ> delayed(80000);
        std::vector<double> symbols(8002);
        for(auto& z:symbols)z=(rng()%2?1:-1)*0.5;
        for(std::size_t i=0;i<delayed.size();++i){
            const double t=std::max(0.0,double(i)-2.3);
            const auto n=static_cast<std::size_t>(t);
            const double mu=t-double(n);
            delayed[i]=symbols[n/l]*(1-mu)+symbols[(n+1)/l]*mu;
        }
        TimingRecovery timing(l);std::vector<IQ> mf;auto recovered=timing.process(delayed,mf);
        double phase=0;
        for(std::size_t i=recovered.phase.size()-1000;i<recovered.phase.size();++i)phase+=recovered.phase[i]/1000;
        require(std::abs(phase-1.3)<0.5,"Gardner acquires fractional symbol phase");
        std::cout<<"Gardner: state preserved across buffers; phase="<<phase<<" samples (expected ~1.3)\n";
        std::vector<IQ> tone(2048);for(std::size_t i=0;i<tone.size();++i)tone[i]=std::polar(0.5,2*3.141592653589793*128*double(i)/2048);
        std::vector<double>x,y;spectrum(tone,2e6,x,y);
        const auto peak=static_cast<std::size_t>(std::max_element(y.begin(),y.end())-y.begin());
        require(std::abs(x[peak]-125)<0.01,"FFT frequency axis and shift");
        require(std::abs(y[peak]+6.0206)<0.05,"FFT dBFS calibration");
        std::cout<<"FFT: 125 kHz / -6.02 dBFS; all checks passed\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<'\n';return 1;}
}
