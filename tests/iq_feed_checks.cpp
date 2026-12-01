#include "iq_feed.hpp"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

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
        require_feed(std::filesystem::file_size(path)<40000,"feed file never grows with capture duration");
        std::cout<<"IQ feed: raw values, bounded buffer, start order, RX restart, stale/stop and cross-process delivery passed\n";
        std::filesystem::remove_all(folder);return 0;
    }catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<'\n';std::filesystem::remove_all(folder);return 1;}
}
