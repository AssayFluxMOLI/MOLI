#include "moli/engine/engine.hpp"
#include <cassert>
#include <memory>
#include <string>
#include <utility>
using namespace moli::engine;
namespace {
class EchoTool final:public Tool {
 std::string name_;
public:
 explicit EchoTool(std::string n):name_(std::move(n)){}
 std::string name()const override{return name_;}
 ToolResult execute(const ToolContext& c,const Payload& in)override{
  Payload out=in; out["job"]=c.job.id; out["prior_count"]=std::to_string(c.prior_outputs.size());
  if(!c.prior_outputs.empty()) out["previous_result"]=c.prior_outputs.rbegin()->second.at("result");
  out["result"]=name_+"-done"; return ToolResult::ok(std::move(out));
 }
};
class FailingTool final:public Tool {
public:
 std::string name()const override{return "fail";}
 ToolResult execute(const ToolContext&,const Payload&)override{return ToolResult::fail("intentional test failure");}
};
void handoff(){
 ToolRegistry r; r.add(std::make_shared<EchoTool>("prepare")); r.add(std::make_shared<EchoTool>("render")); Engine e(r);
 JobRequest j{"job-1","prepare then render",{{"asset","clip.mp4"}}};
 JobPlan p{{{"prepare-step","prepare",{},1},{"render-step","render",{{"quality","high"}},1}}};
 auto x=e.run(j,p); assert(x.success&&x.steps.size()==2);
 assert(x.steps[0].status==StepStatus::succeeded&&x.steps[1].status==StepStatus::succeeded);
 assert(x.outputs.at("render-step").at("previous_result")=="prepare-done");
 assert(x.outputs.at("render-step").at("quality")=="high");
}
void failure_stops(){
 ToolRegistry r; r.add(std::make_shared<FailingTool>()); r.add(std::make_shared<EchoTool>("not-run")); Engine e(r);
 JobRequest j{"job-2","failure handling",{}}; JobPlan p{{{"bad","fail",{},1},{"later","not-run",{},1}}};
 auto x=e.run(j,p); assert(!x.success&&x.steps.size()==2);
 assert(x.steps[0].status==StepStatus::failed&&x.steps[1].status==StepStatus::skipped);
 assert(x.outputs.empty());
}
void preflight(){
 ToolRegistry r; r.add(std::make_shared<EchoTool>("known")); Engine e(r);
 JobRequest j{"job-3","validation",{}}; JobPlan p{{{"first","known",{},1},{"second","missing",{},1}}};
 auto x=e.run(j,p); assert(!x.success&&x.steps.empty()); assert(x.error.find("missing")!=std::string::npos);
}
}
int main(){handoff();failure_stops();preflight();return 0;}
