#include "iq_feed.hpp"
#include "convolution.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>
#include <cmath>

void require_feed(bool condition,const char* text){if(!condition)throw std::runtime_error(text);}
int main(){
    char directory[]="/private/tmp/sdr-iq-check-XXXXXX";
#if !defined(__APPLE__)
    char linux_directory[]="/tmp/sdr-iq-check-XXXXXX";
    char* folder=mkdtemp(linux_directory);
#else
    char* folder=mkdtemp(directory);
#endif
    if(!folder)return 1;
    const std::string path=std::string(folder)+"/rx_live.iq";
    try{
        IQSubscriber reader(path,100);
        reader.poll();require_feed(reader.state()==FeedState::Waiting,"GUI can start before RX");
        {
            IQPublisher writer(path,2e6);require_feed(writer.available(),"publisher opens");
            IQPublisher duplicate(path);require_feed(!duplicate.available(),"one writer per feed");
            const int16_t iq[]={-2048,2047,0,123,456,-789};
            writer.push(iq,3,true);reader.poll();auto f=reader.frame();
            require_feed(f&&f->i.size()==3,"subscriber receives a frame");
            require_feed(f->i[0]==-2048&&f->q[0]==2047&&f->i[2]==456&&f->q[2]==-789,"raw signed I/Q preserved exactly");
            require_feed(f->sample_rate==2e6&&f->total_samples==3,"metadata preserved");
            std::vector<int16_t> large(20000);
            for(std::size_t k=0;k<10000;++k){large[2*k]=int16_t(k);large[2*k+1]=int16_t(-int(k));}
            writer.push(large.data(),10000,true);reader.poll();f=reader.frame();
            require_feed(f&&f->i.size()==8192&&f->i.front()==1808&&f->i.back()==9999,"bounded latest-frame buffer");
            require_feed(f->total_samples==10003,"full sample counter");
            IQSubscriber late(path);late.poll();require_feed(bool(late.frame()),"GUI can start after RX");
            usleep(120000);reader.poll();require_feed(reader.state()==FeedState::Stale&&!reader.frame(),"stalled RX clears stale data");
        }
        reader.poll();require_feed(reader.state()==FeedState::Stopped&&!reader.frame(),"RX stop clears GUI");
        const pid_t child=fork();require_feed(child>=0,"fork publisher");
        if(child==0){
            {
                IQPublisher writer(path);if(!writer.available())_exit(2);
                for(int n=1;n<=100;++n){
                    std::vector<int16_t> block(3840);
                    for(std::size_t k=0;k<1920;++k){block[2*k]=int16_t(n);block[2*k+1]=int16_t(-n);}
                    writer.push(block.data(),1920,true);usleep(1000);
                }
            }
            _exit(0);
        }
        int received=0,status=0;
        while(waitpid(child,&status,WNOHANG)==0){
            reader.poll();auto f=reader.frame();
            if(f){++received;for(std::size_t i=0;i<f->i.size();++i)require_feed(f->q[i]==-f->i[i],"no torn I/Q pairs across processes");}
            usleep(2000);
        }
        require_feed(WIFEXITED(status)&&WEXITSTATUS(status)==0&&received>0,"real cross-process delivery");
        reader.poll();require_feed(reader.state()==FeedState::Stopped,"restart and process stop tracked");
        require_feed(std::filesystem::file_size(path)<70000,"feed file never grows with capture duration");
        // Compare the published stream with a direct convolution, across uneven
        // USB chunks, a ring wrap and GUI frames skipped by the reader.
        for(std::size_t length:{4u,10u}){
            const auto filtered_path=path+std::to_string(length);
            IQPublisher writer(filtered_path,2e6,length);IQSubscriber filtered(filtered_path);
            MatchedFilter rx_filter(length);
            require_feed(writer.available(),"matched publisher opens");
            std::vector<int16_t> signal(2*12000);
            for(std::size_t k=0;k<12000;++k){signal[2*k]=int16_t(int(k*37%60001)-30000);signal[2*k+1]=int16_t(int(k*53%60001)-30000);}
            std::size_t offset=0;
            for(std::size_t chunk:{1u,2u,137u,1920u,9940u}){
                std::vector<std::complex<double>> output(chunk);
                for(std::size_t k=0;k<chunk;++k)
                    output[k]=rx_filter.process({double(signal[2*(offset+k)]),double(signal[2*(offset+k)+1])});
                writer.push(output.data(),chunk,true);offset+=chunk;
            }
            filtered.poll();const auto f=filtered.frame();
            require_feed(f&&f->filter_length==length&&f->i.size()==8192,"filter length and float payload transmitted");
            for(std::size_t k=0;k<f->i.size();++k){
                const auto n=12000-f->i.size()+k;long i=0,q=0;
                for(std::size_t tap=0;tap<length&&tap<=n;++tap){i+=signal[2*(n-tap)];q+=signal[2*(n-tap)+1];}
                require_feed(f->i[k]==float(i)&&f->q[k]==float(q),"stream matches full convolution across chunks and ring wrap");
                require_feed(std::abs(f->magnitude[k]-std::hypot(float(i),float(q)))<0.1f,"magnitude is calculated AFTER convolution");
            }
            writer.reset();rx_filter.reset();filtered.poll();require_feed(!filtered.frame(),"overflow clears displayed history");
            const int16_t impulse[]={30000,-30000,0,0,0,0,0,0,0,0};
            std::vector<std::complex<double>> impulse_output(5);
            for(std::size_t k=0;k<5;++k)impulse_output[k]=rx_filter.process({double(impulse[2*k]),double(impulse[2*k+1])});
            writer.push(impulse_output.data(),5,true);filtered.poll();const auto impulse_frame=filtered.frame();
            for(std::size_t k=0;k<5;++k)require_feed(impulse_frame->i[k]==(k<length?30000:0),"impulse response and history reset");
            writer.reset();rx_filter.reset();std::vector<std::complex<double>> dc(length);
            for(auto& value:dc)value=rx_filter.process({30000,30000});
            writer.push(dc.data(),dc.size(),true);
            filtered.poll();require_feed(filtered.frame()->i.back()==float(30000*length),"convolution does not clip to int16 range");
            // Directly supplied fractional outputs must pass through unchanged:
            // this catches accidental double filtering or integer conversion.
            writer.reset();const std::complex<double> ready[]={{0.25,-0.75},{1.5,2.25}};
            writer.push(ready,2,true);filtered.poll();
            require_feed(filtered.frame()->i[0]==0.25f&&filtered.frame()->q[1]==2.25f,"transport does not filter or quantize prepared outputs");
        }
        // Standalone MatchedFilter must also equal full convolution on complex,
        // non-integer data, including the tail when zeros are explicitly fed.
        const std::vector<std::complex<double>> input={{0.5,-1.25},{-2.75,4.5},{1.125,2.25},{3.5,-0.75}};
        for(std::size_t length:{1u,4u,10u}){
            MatchedFilter filter(length);
            const auto reference=convolve(input,std::vector<double>(length,1.0));
            for(std::size_t k=0;k<reference.size();++k){
                const auto actual=filter.process(k<input.size()?input[k]:std::complex<double>{});
                require_feed(std::abs(actual-reference[k])<1e-12,"MatchedFilter equals full complex convolution");
            }
        }
        std::cout<<"IQ feed: raw values, streaming convolution, overflow reset, float headroom, start/stop and cross-process delivery passed\n";
        std::filesystem::remove_all(folder);return 0;
    }catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<'\n';std::filesystem::remove_all(folder);return 1;}
}
