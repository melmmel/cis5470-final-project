// usage: double-free [-v] <prog.ll> <prog.pts.json>
//   -v   also print the IN and OUT facts of every basic block

#include "llvm/IR/CFG.h"
#include "llvm/IR/DebugInfoMetadata.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/ModuleSlotTracker.h"
#include "llvm/IRReader/IRReader.h"
#include "llvm/Support/JSON.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"

#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace llvm;

class PointsTo {
public:
  bool load(const std::string &Path) {
    auto Buffer = MemoryBuffer::getFile(Path);
    if (!Buffer) {
      errs() << "error: cannot read " << Path << "\n";
      return false;
    }
    Expected<json::Value> Parsed = json::parse((*Buffer)->getBuffer());
    if (!Parsed) {
      errs() << "error: " << Path << " is not valid JSON: "
             << toString(Parsed.takeError()) << "\n";
      return false;
    }
    const json::Object *Root = Parsed->getAsObject();
    const json::Object *Locals = Root ? Root->getObject("locals") : nullptr;
    if (!Locals) {
      errs() << "error: " << Path << " has no \"locals\" object\n";
      return false;
    }
    for (const auto &[FunctionName, FunctionLocals] : *Locals) {
      const json::Object *LocalMap = FunctionLocals.getAsObject();
      if (!LocalMap)
        continue;
      for (const auto &[LocalName, Objects] : *LocalMap) {
        const json::Array *List = Objects.getAsArray();
        if (!List)
          continue;
        auto &Set = Sets[FunctionName.str()][LocalName.str()];
        for (const json::Value &Obj : *List)
          if (auto S = Obj.getAsString())
            Set.insert(S->str());
      }
    }
    return true;
  }

  std::set<std::string> query(const std::string &Function,
                              const std::string &Local) const {
    auto F = Sets.find(Function);
    if (F == Sets.end())
      return {};
    auto L = F->second.find(Local);
    if (L == F->second.end())
      return {};
    return L->second;
  }

private:
  std::map<std::string, std::map<std::string, std::set<std::string>>> Sets;
};

std::string nameOf(const Value &V, ModuleSlotTracker &MST) {
  std::string S;
  raw_string_ostream OS(S);
  V.printAsOperand(OS, /*PrintType=*/false, MST);
  return OS.str();
}

bool isCallTo(const Instruction &I, StringRef Name) {
  if (const auto *Call = dyn_cast<CallInst>(&I))
    if (const Function *Callee = Call->getCalledFunction())
      return Callee->getName() == Name;
  return false;
}

unsigned lineOf(const Instruction &I) {
  if (const DebugLoc &Loc = I.getDebugLoc())
    return Loc.getLine();
  return 0;
}

std::string fileOf(const Instruction &I) {
  if (const DebugLoc &Loc = I.getDebugLoc())
    if (const auto *Scope = dyn_cast<DIScope>(Loc.getScope()))
      return Scope->getFilename().str();
  return "?";
}

enum class State { Alloc, Freed };

using Fact = std::pair<std::string, State>;
using Facts = std::set<Fact>;

std::string toString(State S) { return S == State::Alloc ? "Alloc" : "Freed"; }

std::string toString(const Facts &Fs) {
  std::string Out = "{";
  for (const Fact &F : Fs)
    Out += " (" + F.first + "," + toString(F.second) + ")";
  return Out + " }";
}

class DoubleFreeAnalysis {
public:
  DoubleFreeAnalysis(Function &F, const PointsTo &PTS, ModuleSlotTracker &MST)
      : F(F), PTS(PTS), MST(MST) {
    MST.incorporateFunction(F);
  }

  void run() {
    std::deque<Instruction *> Worklist;
    std::set<Instruction *> OnWorklist;
    for (BasicBlock &BB : F)
      for (Instruction &I : BB) {
        Worklist.push_back(&I);
        OnWorklist.insert(&I);
      }

    while (!Worklist.empty()) {
      Instruction *I = Worklist.front();
      Worklist.pop_front();
      OnWorklist.erase(I);

      Facts NewIn;
      for (Instruction *Pred : predecessorsOf(I))
        NewIn.insert(Out[Pred].begin(), Out[Pred].end());
      In[I] = NewIn;

      Facts NewOut = transfer(*I, NewIn);

      if (NewOut != Out[I]) {
        Out[I] = NewOut;
        for (Instruction *Succ : successorsOf(I))
          if (OnWorklist.insert(Succ).second)
            Worklist.push_back(Succ);
      }
    }
  }

  void report(const std::map<std::string, std::string> &SiteLabel,
              unsigned &NumReports) {
    for (BasicBlock &BB : F)
      for (Instruction &I : BB)
        if (isCallTo(I, "free"))
          check(I, In[&I], SiteLabel, NumReports);
  }

  void printBlocks() {
    outs() << "function " << F.getName() << "\n";
    for (BasicBlock &BB : F) {
      outs() << "  block " << nameOf(BB, MST) << "\n"
             << "    IN  = " << toString(In[&BB.front()]) << "\n"
             << "    OUT = " << toString(Out[BB.getTerminator()]) << "\n";
    }
  }

private:
  Function &F;
  const PointsTo &PTS;
  ModuleSlotTracker &MST;
  std::map<Instruction *, Facts> In, Out;

  std::vector<Instruction *> predecessorsOf(Instruction *I) {
    if (Instruction *Prev = I->getPrevNode())
      return {Prev};
    std::vector<Instruction *> Result;
    for (BasicBlock *Pred : predecessors(I->getParent()))
      Result.push_back(Pred->getTerminator());
    return Result;
  }

  std::vector<Instruction *> successorsOf(Instruction *I) {
    if (Instruction *Next = I->getNextNode())
      return {Next};
    std::vector<Instruction *> Result;
    for (BasicBlock *Succ : successors(I->getParent()))
      Result.push_back(&Succ->front());
    return Result;
  }

  std::set<std::string> heapObjectsOfArg(Instruction &I) {
    const Value *Arg = cast<CallInst>(I).getArgOperand(0);
    std::set<std::string> Result;
    for (const std::string &Obj : PTS.query(F.getName().str(), nameOf(*Arg, MST)))
      if (Obj.rfind("heap:", 0) == 0)
        Result.insert(Obj);
    return Result;
  }

  void genKill(Instruction &I, Facts &Gen, Facts &Kill) {
    if (isCallTo(I, "malloc")) {
      std::string Site = "heap:" + F.getName().str() + ":" + nameOf(I, MST);
      Gen = {{Site, State::Alloc}};
      Kill = {{Site, State::Alloc}, {Site, State::Freed}};
    } else if (isCallTo(I, "free")) {
      std::set<std::string> P = heapObjectsOfArg(I);
      for (const std::string &Site : P)
        Gen.insert({Site, State::Freed});
      if (P.size() == 1)
        Kill = {{*P.begin(), State::Alloc}};
    }
  }

  Facts transfer(Instruction &I, const Facts &InFacts) {
    Facts Gen, Kill;
    genKill(I, Gen, Kill);
    Facts Result = InFacts;
    for (const Fact &K : Kill)
      Result.erase(K);
    Result.insert(Gen.begin(), Gen.end());
    return Result;
  }

  void check(Instruction &I, const Facts &InFacts,
             const std::map<std::string, std::string> &SiteLabel,
             unsigned &NumReports) {
    std::set<std::string> P = heapObjectsOfArg(I);
    for (const std::string &Site : P) {
      if (!InFacts.count({Site, State::Freed}))
        continue;
      bool Definite = P.size() == 1 && !InFacts.count({Site, State::Alloc});
      auto Label = SiteLabel.find(Site);
      outs() << fileOf(I) << ":" << lineOf(I) << ": "
             << (Definite ? "definite" : "possible") << " double free of "
             << (Label != SiteLabel.end() ? Label->second : Site) << " in "
             << F.getName() << "\n";
      ++NumReports;
    }
  }
};

int main(int argc, char **argv) {
  bool Verbose = argc == 4 && StringRef(argv[1]) == "-v";
  if (argc != 3 && !Verbose) {
    errs() << "usage: " << argv[0] << " [-v] <prog.ll> <prog.pts.json>\n";
    return 2;
  }
  const char *IRPath = argv[argc - 2];
  const char *JSONPath = argv[argc - 1];

  LLVMContext Context;
  SMDiagnostic Err;
  std::unique_ptr<Module> M = parseIRFile(IRPath, Err, Context);
  if (!M) {
    Err.print(argv[0], errs());
    return 2;
  }

  PointsTo PTS;
  if (!PTS.load(JSONPath))
    return 2;

  ModuleSlotTracker MST(M.get());

  std::map<std::string, std::string> SiteLabel;
  for (Function &F : *M) {
    MST.incorporateFunction(F);
    for (BasicBlock &BB : F)
      for (Instruction &I : BB)
        if (isCallTo(I, "malloc"))
          SiteLabel["heap:" + F.getName().str() + ":" + nameOf(I, MST)] =
              "malloc@line " + std::to_string(lineOf(I));
  }

  unsigned NumReports = 0;
  for (Function &F : *M) {
    if (F.isDeclaration())
      continue;
    DoubleFreeAnalysis Analysis(F, PTS, MST);
    Analysis.run();
    if (Verbose)
      Analysis.printBlocks();
    Analysis.report(SiteLabel, NumReports);
  }

  if (NumReports == 0)
    outs() << "no double free found\n";
  return NumReports == 0 ? 0 : 1;
}
