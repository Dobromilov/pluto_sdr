#include "iq_feed.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace {
constexpr std::size_t capacity=8192;
constexpr std::uint32_t magic=0x53445231;
struct SharedFrame {
    std::uint32_t signature,version,count,running;
    std::uint64_t timestamp,total;
    double rate;
    int16_t iq[2*capacity];
};
bool valid(const SharedFrame& f){return f.signature==magic&&f.version==1&&f.count<=capacity;}
}
std::uint64_t iq_monotonic_ns(){timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);return std::uint64_t(t.tv_sec)*1000000000ULL+std::uint64_t(t.tv_nsec);}

struct IQPublisher::Impl {
    int fd=-1,owner=-1;SharedFrame* map=nullptr;
    std::array<int16_t,2*capacity> ring{};
    std::size_t head=0,size=0;std::uint64_t total=0,last=0;
    double rate;std::string failure;
    Impl(const std::string& path,double fs):rate(fs){
        owner=open((path+".lock").c_str(),O_RDWR|O_CREAT,0600);
        if(owner<0||flock(owner,LOCK_EX|LOCK_NB)<0){failure="Другой RX уже публикует "+path;return;}
        fd=open(path.c_str(),O_RDWR|O_CREAT,0600);
        if(fd<0||flock(fd,LOCK_EX|LOCK_NB)<0){failure="Не удалось открыть "+path+": "+std::strerror(errno);return;}
        if(ftruncate(fd,sizeof(SharedFrame))<0){failure=std::strerror(errno);flock(fd,LOCK_UN);return;}
        void* address=mmap(nullptr,sizeof(SharedFrame),PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
        if(address==MAP_FAILED){failure=std::strerror(errno);flock(fd,LOCK_UN);return;}
        map=static_cast<SharedFrame*>(address);std::memset(map,0,sizeof(*map));
        map->signature=magic;map->version=1;map->rate=rate;map->running=1;
        flock(fd,LOCK_UN);
    }
    ~Impl(){
        if(map){
            if(flock(fd,LOCK_EX)==0){map->running=0;map->count=0;map->timestamp=iq_monotonic_ns();flock(fd,LOCK_UN);}
            munmap(map,sizeof(SharedFrame));
        }
        if(fd>=0)close(fd);
        if(owner>=0)close(owner);
    }
    void push(const int16_t* data,std::size_t count,bool force){
        if(!map||!count)return;
        total+=count;
        if(count>=capacity){
            std::memcpy(ring.data(),data+2*(count-capacity),sizeof(int16_t)*2*capacity);head=0;size=capacity;
        }else{
            const auto first=std::min(count,capacity-head);
            std::memcpy(ring.data()+2*head,data,first*2*sizeof(int16_t));
            if(first<count)std::memcpy(ring.data(),data+2*first,(count-first)*2*sizeof(int16_t));
            head=(head+count)%capacity;size=std::min(size+count,capacity);
        }
        const auto now=iq_monotonic_ns();
        if(!force&&now-last<16000000)return;
        if(flock(fd,LOCK_EX|LOCK_NB)<0)return;
        map->timestamp=now;map->total=total;map->count=std::uint32_t(size);map->running=1;
        const auto start=(head+capacity-size)%capacity;
        const auto first=std::min(size,capacity-start);
        std::memcpy(map->iq,ring.data()+2*start,first*2*sizeof(int16_t));
        if(first<size)std::memcpy(map->iq+2*first,ring.data(),(size-first)*2*sizeof(int16_t));
        flock(fd,LOCK_UN);last=now;
    }
};
IQPublisher::IQPublisher(const std::string& path,double fs):impl_(std::make_unique<Impl>(path,fs)){}
IQPublisher::~IQPublisher()=default;
bool IQPublisher::available()const{return impl_->map!=nullptr;}
const std::string& IQPublisher::error()const{return impl_->failure;}
void IQPublisher::push(const int16_t* data,std::size_t count,bool force){impl_->push(data,count,force);}

struct IQSubscriber::Impl {
    std::string path,text="Ожидание терминального RX";
    int fd=-1;const SharedFrame* map=nullptr;
    FeedState status=FeedState::Waiting;
    std::shared_ptr<const IQFrame> latest;
    std::uint64_t stale_ns;
    explicit Impl(std::string name,unsigned stale):path(std::move(name)),stale_ns(std::uint64_t(stale)*1000000){}
    ~Impl(){if(map)munmap(const_cast<SharedFrame*>(map),sizeof(SharedFrame));if(fd>=0)close(fd);}
    void poll(){
        if(!map){
            if(fd<0)fd=open(path.c_str(),O_RDONLY);
            if(fd<0){text="Ожидание RX: "+path;return;}
            struct stat stat{};
            if(fstat(fd,&stat)<0||stat.st_size!=static_cast<off_t>(sizeof(SharedFrame))){status=FeedState::Error;text="Неверный формат "+path;return;}
            void* address=mmap(nullptr,sizeof(SharedFrame),PROT_READ,MAP_SHARED,fd,0);
            if(address==MAP_FAILED){status=FeedState::Error;text=std::strerror(errno);return;}
            map=static_cast<const SharedFrame*>(address);
        }
        SharedFrame copy{};bool copied=false;
        if(flock(fd,LOCK_SH|LOCK_NB)==0){std::memcpy(&copy,map,sizeof(copy));flock(fd,LOCK_UN);copied=true;}
        if(copied){
            if(!valid(copy)){status=FeedState::Error;text="Неверный заголовок I/Q";latest.reset();return;}
            if(!copy.running){status=FeedState::Stopped;text="RX остановлен в терминале";latest.reset();return;}
            if(copy.count&&(!latest||latest->received_ns!=copy.timestamp)){
                auto f=std::make_shared<IQFrame>();f->total_samples=copy.total;f->received_ns=copy.timestamp;f->sample_rate=copy.rate;
                f->i.resize(copy.count);f->q.resize(copy.count);f->magnitude.resize(copy.count);
                for(std::size_t k=0;k<copy.count;++k){f->i[k]=float(copy.iq[2*k]);f->q[k]=float(copy.iq[2*k+1]);f->magnitude[k]=std::hypot(f->i[k],f->q[k]);}
                latest=std::move(f);
            }
        }
        if(!latest){status=FeedState::Waiting;text="RX открыт · ожидание отсчётов";return;}
        const auto now=iq_monotonic_ns();
        if(now<latest->received_ns||now-latest->received_ns>stale_ns){status=FeedState::Stale;text="Нет свежих данных RX · проверьте терминал и USB";latest.reset();return;}
        status=FeedState::Live;text="LIVE · сырые I/Q из терминального RX";
    }
};
IQSubscriber::IQSubscriber(std::string path,unsigned stale):impl_(std::make_unique<Impl>(std::move(path),stale)){}
IQSubscriber::~IQSubscriber()=default;
void IQSubscriber::poll(){impl_->poll();}
FeedState IQSubscriber::state()const{return impl_->status;}
std::shared_ptr<const IQFrame> IQSubscriber::frame()const{return impl_->latest;}
const std::string& IQSubscriber::message()const{return impl_->text;}
