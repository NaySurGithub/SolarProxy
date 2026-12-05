#include "solar/interface/module/DduiClickUi.h"
#include "solar/interface/module/ModuleContext.h"
#include "solar/interface/module/ModuleHost.h"
#include "solar/interface/module/Translate.h"
#include "Network/BedrockConnection.h"
#include "Protocol/Packets/ClientboundDataDrivenUIShowScreenPacket.h"
#include "Protocol/Packets/ClientboundDataDrivenUICloseScreenPacket.h"
#include "Protocol/Packets/ClientboundDataStorePacket.h"
#include "Protocol/Packets/ServerboundDataStorePacket.h"
#include "Protocol/Packets/ServerboundDataDrivenScreenClosedPacket.h"
#include "Core/Json/Json.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cctype>
#include <limits>
#include <stdexcept>
namespace solar {
namespace {
using V = DataStoreChangeValue;
V str(std::string s) { V v; v.mType=DataStoreChangeValueType::String; v.mStringValue=std::move(s); return v; }
V flag(bool b) { V v; v.mType=DataStoreChangeValueType::Bool; v.mBoolValue=b; return v; }
V num(int64_t n) { V v; v.mType=DataStoreChangeValueType::Long; v.mLongValue=n; return v; }
V obj(std::initializer_list<std::pair<std::string,V>> p = {}) { V v; v.mType=DataStoreChangeValueType::Map; v.mMapValue=p; return v; }
void put(V &v, std::string key, V value) { v.mMapValue.emplace_back(std::move(key),std::move(value)); }
int add(V &layout, V element) { const int i=static_cast<int>(layout.mMapValue.size()); put(layout,std::to_string(i),std::move(element)); return i; }
V element(const std::string &kind,const std::string &label) {
    return obj({{"label",str(label)},{"visible",flag(true)},{kind+"_visible",flag(true)},{"disabled",flag(false)}});
}
V button(const std::string &label) { auto v=element("button",label);put(v,"onClick",num(0));put(v,"tooltip",str(""));return v; }
V toggle(const std::string &label,bool enabled) { auto v=element("toggle",label);put(v,"toggled",flag(enabled));put(v,"description",str(""));return v; }
V field(const std::string &label,const std::string &value) { auto v=element("textfield",label);put(v,"text",str(value));put(v,"description",str(""));return v; }
V dropdown(const std::string &label,const std::vector<std::string> &labels,int selected) {
    auto v=element("dropdown",label);auto items=obj();
    for(size_t i=0;i<labels.size();++i)put(items,std::to_string(i),obj({{"label",str(labels[i])},{"description",str("")},{"value",num(static_cast<int64_t>(i))}}));
    put(items,"length",num(static_cast<int64_t>(labels.size())));put(v,"items",items);put(v,"value",num(selected));put(v,"description",str(""));return v;
}
std::string path(int i,const char *leaf) { return "layout["+std::to_string(i)+"]."+leaf; }
std::string normalized(const std::string &s) {
    std::string out;
    for(char c:s) { if(c=='[')out+='.'; else if(c!=']')out+=c; }
    return out;
}
std::string lower(std::string s) { for(char &c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s; }
constexpr int32_t kFormBase=0x53000000;
std::atomic<int32_t> serial{0};
const std::vector<ModuleCategory> categories={ModuleCategory::Combat,ModuleCategory::Movement,ModuleCategory::Player,ModuleCategory::Visual,ModuleCategory::World,ModuleCategory::Misc};
}
bool DduiClickUi::open(ModuleContext &context) {
    auto *host = context.moduleHost();
    if (!host) return false;
    show(context, *host);
    return true;
}

bool DduiClickUi::handleIncoming(ModuleContext &context, BedrockConnection &connection,
                               const std::string &payload) {
    MinecraftPacketIds id;
    if (!BedrockConnection::peekPacketId(payload, id) ||
        (id != MinecraftPacketIds::ServerboundDataStore &&
         id != MinecraftPacketIds::ServerboundDataDrivenScreenClosed)) {
        return false;
    }
    const auto packet = connection.decode(payload);
    return packet && handle(context, *packet);
}

void DduiClickUi::show(ModuleContext &context,ModuleHost &host) {
    if(form_)close();
    context_=&context;host_=&host;form_=kFormBase+(++serial);
    property_="custom_form_data_"+std::to_string(form_);ownedForms_.insert(form_);ownedProperties_.insert(property_);query_.clear();category_=0;revision_=0;
    home();
    ClientboundDataDrivenUIShowScreenPacket show;
    show.mScreenId="minecraft:custom_form";show.mFormId=form_;show.mHasDataInstanceId=true;show.mDataInstanceId=form_;
    context.sendToPlayer(show);
    context.logger().debug("ddui","Opened Solar ClickUI form="+std::to_string(form_));
}
void DduiClickUi::reset() {form_=0;property_.clear();handlers_.clear();rows_.clear();counts_.clear();clicks_.clear();pending_.clear();context_=nullptr;host_=nullptr;}
void DduiClickUi::close() {
    if(!context_||!form_)return;
    ClientboundDataDrivenUICloseScreenPacket close;close.mHasFormId=true;close.mFormId=form_;context_->sendToPlayer(close);
    ClientboundDataStorePacket remove;DataStoreAction action;action.mType=DataStoreActionType::Change;
    action.mChange.mDataStoreName="minecraft";action.mChange.mProperty=property_;action.mChange.mUpdateCount=++revision_;
    remove.mUpdates.push_back(action);context_->sendToPlayer(remove);reset();
}
void DduiClickUi::publish(V layout) {
    if(page_!=Page::Home) {
        const int back=add(layout,button(tr(*context_,"Back")));
        handlers_[normalized(path(back,"onClick"))]=[this](const DataStoreScalar &){
            if(page_==Page::Settings)list();else home();
        };
    }
    put(layout,"length",num(static_cast<int64_t>(layout.mMapValue.size())));
    auto root=obj({{"title",str("Solar")},{"layout",layout},{"closeButton",obj({{"label",str(tr(*context_,"Close"))},{"visible",flag(page_==Page::Home)},{"button_visible",flag(page_==Page::Home)},{"onClick",num(0)}})}});
    DataStoreAction action;action.mType=DataStoreActionType::Change;action.mChange.mDataStoreName="minecraft";
    action.mChange.mProperty=property_;action.mChange.mUpdateCount=++revision_;action.mChange.mNewValue=std::move(root);
    ClientboundDataStorePacket data;data.mUpdates.push_back(std::move(action));context_->sendToPlayer(data);
    counts_.clear();clicks_.clear();pending_.clear();
}
void DduiClickUi::patch(const std::string &p,const V &v) {
    DataStoreAction a;a.mType=DataStoreActionType::Update;auto &u=a.mUpdate;
    u.mDataStoreName="minecraft";u.mProperty=property_;u.mPath=p;u.mUpdateCount=revision_;u.mPathUpdateCount=++counts_[normalized(p)];
    switch(v.mType) {
    case DataStoreChangeValueType::Bool:u.mData.mType=DataStoreScalarType::Bool;u.mData.mBoolValue=v.mBoolValue;break;
    case DataStoreChangeValueType::String:u.mData.mType=DataStoreScalarType::String;u.mData.mStringValue=v.mStringValue;break;
    case DataStoreChangeValueType::Long:u.mData.mType=DataStoreScalarType::Number;u.mData.mNumberValue=static_cast<double>(v.mLongValue);break;
    default:return;
    }
    pending_.push_back(std::move(a));
}
void DduiClickUi::flush() {if(pending_.empty())return;ClientboundDataStorePacket p;p.mUpdates=std::move(pending_);pending_.clear();context_->sendToPlayer(p);}
void DduiClickUi::filter() {
    const auto q=lower(query_);
    for(auto &row:rows_)if(auto *m=host_->find(row.id)) {
        const auto &info=m->info();
        bool visible=(category_==0||info.category==categories[static_cast<size_t>(category_-1)]) &&
            (q.empty()||lower(info.name+" "+info.description+" "+tr(*context_,info.description)).find(q)!=std::string::npos);
        if(visible==row.visible)continue;row.visible=visible;
        for(const auto &entry:std::vector<std::pair<int,std::string>>{{row.toggle,"toggle_visible"},{row.button,"button_visible"}}) {
            patch(path(entry.first,"visible"),flag(visible));patch("layout["+std::to_string(entry.first)+"]."+entry.second,flag(visible));
        }
    }
}
void DduiClickUi::home() {
    page_=Page::Home;
    handlers_.clear();rows_.clear();query_.clear();category_=0;
    V layout=obj();
    const std::vector<std::string> labels={"Combat","Movement","Player","Visual","World","Misc"};
    for(size_t i=0;i<labels.size();++i) {
        const int index=add(layout,button(tr(*context_,labels[i])));
        handlers_[normalized(path(index,"onClick"))]=[this,i](const DataStoreScalar &){
            category_=static_cast<int>(i)+1;query_.clear();list();
        };
    }
    publish(std::move(layout));
}
void DduiClickUi::list() {
    if(category_<1||category_>static_cast<int>(categories.size())){home();return;}
    handlers_.clear();rows_.clear();V layout=obj();
    page_=Page::Modules;
    int search=add(layout,field(tr(*context_,"Search"),query_));
    handlers_[normalized(path(search,"text"))]=[this](const DataStoreScalar &v){if(v.mType!=DataStoreScalarType::String||v.mStringValue.size()>128)return;query_=v.mStringValue;filter();};
    auto modules=host_->modules();std::sort(modules.begin(),modules.end(),[](auto *a,auto *b){return a->info().name<b->info().name;});
    for(auto *m:modules) {
        if(m->info().category!=categories[static_cast<size_t>(category_-1)])continue;
        const auto id=m->info().id;
        const auto premiumLabel=host_->requiresPremium(*m)?" [Premium]":"";
        int t=add(layout,toggle(m->info().name+premiumLabel,host_->isEnabled(*m)));
        int b=add(layout,button(m->info().name+premiumLabel+" — "+tr(*context_,"Settings")));
        rows_.push_back({id,t,b,true});
        handlers_[normalized(path(t,"toggled"))]=[this,id,t](const DataStoreScalar &v){if(v.mType!=DataStoreScalarType::Bool)return;if(auto *m=host_->find(id)){host_->setEnabled(*m,v.mBoolValue);patch(path(t,"toggled"),flag(host_->isEnabled(*m)));}};
        handlers_[normalized(path(b,"onClick"))]=[this,id](const DataStoreScalar &){settings(id);};
    }
    publish(std::move(layout));filter();flush();
}
void DduiClickUi::settings(const std::string &id) {
    auto *m=host_->find(id);if(!m)return;host_->refreshSettingOptions();handlers_.clear();rows_.clear();V layout=obj();
    const auto premiumLabel=host_->requiresPremium(*m)?" [Premium]":"";
    auto heading=element("header",m->info().name);put(heading,"text",str(m->info().name+premiumLabel));add(layout,heading);
    page_=Page::Settings;
    int enabled=add(layout,toggle(tr(*context_,"Enabled"),host_->isEnabled(*m)));
    handlers_[normalized(path(enabled,"toggled"))]=[this,id,enabled](const DataStoreScalar &v){if(v.mType!=DataStoreScalarType::Bool)return;if(auto *m=host_->find(id)){host_->setEnabled(*m,v.mBoolValue);patch(path(enabled,"toggled"),flag(host_->isEnabled(*m)));}};
    for(const auto &owned:m->settings()) {
        auto *setting=owned.get();if(setting->formHidden())continue;
        const auto key=setting->key();const auto type=setting->type();const auto label=tr(*context_,setting->label());
        auto options=setting->options();std::string leaf;V node;double scale=1;
        if(type==SettingType::Toggle){node=toggle(label,setting->valueText()=="on");leaf="toggled";}
        else if(!options.empty()) {auto translated=setting->optionLabels(context_->language());auto it=std::find(options.begin(),options.end(),setting->valueText());node=dropdown(label,translated,it==options.end()?0:static_cast<int>(it-options.begin()));leaf="value";}
        else if(type==SettingType::Integer||type==SettingType::Decimal) {
            const double step=type==SettingType::Integer?1:(setting->step()>0?setting->step():.1);
            scale=type==SettingType::Integer?1:std::min(100000.0,std::max(1.0,1.0/step));
            node=element("slider",label+" : "+setting->valueText());put(node,"minValue",num(static_cast<int64_t>(std::llround(setting->minimum()*scale))));put(node,"maxValue",num(static_cast<int64_t>(std::llround(setting->maximum()*scale))));put(node,"step",num(std::max<int64_t>(1,static_cast<int64_t>(std::llround(step*scale)))));put(node,"value",num(static_cast<int64_t>(std::llround(std::stod(setting->valueText())*scale))));put(node,"description",str(""));leaf="value";
        } else {node=field(label,setting->valueText());leaf="text";}
        int index=add(layout,std::move(node));
        handlers_[normalized(path(index,leaf.c_str()))]=[this,id,key,type,options,scale,index,leaf,label](const DataStoreScalar &v){
            auto *module=host_->find(id);if(!module)return;
            SettingBase *s=nullptr;for(const auto &entry:module->settings())if(entry->key()==key)s=entry.get();if(!s)return;
            std::unique_ptr<json::Value> value;
            if(type==SettingType::Toggle&&v.mType==DataStoreScalarType::Bool)value=json::Value::ofBoolean(v.mBoolValue);
            else if(!options.empty()&&v.mType==DataStoreScalarType::Number&&std::isfinite(v.mNumberValue)&&v.mNumberValue>=0&&v.mNumberValue<static_cast<double>(options.size())&&std::floor(v.mNumberValue)==v.mNumberValue)value=json::Value::ofString(options[static_cast<size_t>(v.mNumberValue)]);
            else if((type==SettingType::Integer||type==SettingType::Decimal)&&v.mType==DataStoreScalarType::Number&&std::isfinite(v.mNumberValue)&&std::floor(v.mNumberValue)==v.mNumberValue&&std::abs(v.mNumberValue)<9e15) {double n=v.mNumberValue/scale;if(n<s->minimum()||n>s->maximum())return;value=type==SettingType::Integer?json::Value::ofInteger(static_cast<int64_t>(std::llround(n))):json::Value::ofNumber(n);}
            else if(type==SettingType::Text&&v.mType==DataStoreScalarType::String&&v.mStringValue.size()<=4096)value=json::Value::ofString(v.mStringValue);
            if(!value||!host_->setSettingValue(*module,*s,*value))return;
            if(type==SettingType::Toggle)patch(path(index,leaf.c_str()),flag(s->valueText()=="on"));
            else if(type==SettingType::Integer||type==SettingType::Decimal){patch(path(index,"value"),num(static_cast<int64_t>(std::llround(std::stod(s->valueText())*scale))));patch(path(index,"label"),str(label+" : "+s->valueText()));}
            else if(!options.empty()){auto it=std::find(options.begin(),options.end(),s->valueText());patch(path(index,"value"),num(it==options.end()?0:it-options.begin()));}
            else patch(path(index,"text"),str(s->valueText()));
        };
    }
    for(const auto &action:m->formActions()) {int index=add(layout,button(tr(*context_,action.label)));auto key=action.key;handlers_[normalized(path(index,"onClick"))]=[this,id,key](const DataStoreScalar &){auto *m=host_->find(id);auto *context=context_;close();if(m)m->onAction(*context,key);};}
    publish(std::move(layout));
}
bool DduiClickUi::handle(ModuleContext &context,const Packet &packet) {
    if(auto *closed=dynamic_cast<const ServerboundDataDrivenScreenClosedPacket *>(&packet)) {
        if(!ownedForms_.count(closed->mFormId))return false;
        if(closed->mFormId==form_) {context.logger().debug("ddui","ClickUI closed reason="+std::to_string(static_cast<int>(closed->mCloseReason)));if(closed->mCloseReason==ServerboundDataDrivenScreenClosedPacket::CloseReason::InvalidForm)context.message("DDUI: the client rejected the form.");reset();}return true;
    }
    auto *input=dynamic_cast<const ServerboundDataStorePacket *>(&packet);if(!input)return false;
    const auto &u=input->mUpdate;
    if(u.mDataStoreName!="minecraft"||!ownedProperties_.count(u.mProperty))return false;
    if(u.mProperty!=property_||!form_)return true;
    if(u.mUpdateCount!=revision_||u.mPath.size()>128)return true;
    const auto p=normalized(u.mPath);
    if(p!="closeButton.onClick"&&!handlers_.count(p))return true;
    context.logger().debug("ddui","Client update form="+std::to_string(form_)+" path="+p);

    if(u.mPathUpdateCount<counts_[p])return true;
    counts_[p]=u.mPathUpdateCount;
    if(p=="closeButton.onClick"){
        if(u.mData.mType!=DataStoreScalarType::Number||!std::isfinite(u.mData.mNumberValue)||u.mData.mNumberValue<=clicks_[p])return true;
        clicks_[p]=u.mData.mNumberValue;
        close();
        return true;
    }
    auto it=handlers_.find(p);if(it==handlers_.end())return true;
    if(p.size()>=8&&p.compare(p.size()-8,8,".onClick")==0) {if(u.mData.mType!=DataStoreScalarType::Number||!std::isfinite(u.mData.mNumberValue)||u.mData.mNumberValue<=clicks_[p])return true;clicks_[p]=u.mData.mNumberValue;}
    auto callback=it->second;callback(u.mData);if(context_)flush();return true;
}
}
