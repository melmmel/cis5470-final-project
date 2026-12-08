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
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/raw_ostream.h"

#include <nlohmann/json.hpp>

#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace llvm;

// This code is very verbose (for my own understanding). Apologies for whoever's reading!

// ======== reading the pointer analysis result (.pts.json) ========

class PointsTo {
public:
  bool load(const std::string &Path) {
    // open the pointer analysis result json file
    std::ifstream File(Path);
    if (!File) { // error handling
      errs() << "error: cannot read " << Path << "\n";
      return false;
    }
    // use nlohmann's json parser to convert it into a tree
    nlohmann::json Root = nlohmann::json::parse(File, nullptr, false);
    if (Root.is_discarded() || !Root.contains("locals")) { // error handling
      errs() << "error: " << Path << " is not a points-to JSON file\n";
      return false;
    }
    // copy the tree into `Sets`: function (key 1), local variable (key 2) -> objects (value)
    for (auto &[FunctionName, FunctionLocals] : Root["locals"].items())
      for (auto &[LocalName, Objects] : FunctionLocals.items())
        for (auto &Obj : Objects)
          Sets[FunctionName][LocalName].insert(Obj.get<std::string>());
    return true;
  }

  // Given a function name and a local's name, 
  // it returns the set of objects that local may point to.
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

// ======== reading facts from the IR (.ll) ========

// returns a value's name as it appears in the .ll file, such as "%2" or "%call". 
// It does this by asking LLVM to print the value, and capturing what's printed.
std::string nameOf(const Value &V, ModuleSlotTracker &MST) {
  std::string S;
  raw_string_ostream OS(S);
  V.printAsOperand(OS, /*PrintType=*/false, MST);
  return OS.str();
}

// answers "is this instruction a call to the function with this name?"
// used with "malloc" and "free", to find the only two instructions that change facts.
bool isCallTo(const Instruction &I, StringRef Name) {
  if (const auto *Call = dyn_cast<CallInst>(&I))
    if (const Function *Callee = Call->getCalledFunction())
      return Callee->getName() == Name;
  return false;
}

// returns the C source line an instruction came from,
// or 0 if unknown.
unsigned lineOf(const Instruction &I) {
  if (const DebugLoc &Loc = I.getDebugLoc())
    return Loc.getLine();
  return 0;
}

// returns the name of the C source file an instruction came from, 
// or "?" if unknown.
std::string fileOf(const Instruction &I) {
  if (const DebugLoc &Loc = I.getDebugLoc())
    if (const auto *Scope = dyn_cast<DIScope>(Loc.getScope()))
      return Scope->getFilename().str();
  return "?";
}

// ======== what the analysis tracks: facts (object, state) ========

enum class State { Alloc, Freed };

using Fact = std::pair<std::string, State>;
using Facts = std::set<Fact>;

std::string toString(State S) { return S == State::Alloc ? "Alloc" : "Freed"; }

//  turns a whole set of facts into one line of text, for the verbose output. 
// e.g. { (heap:f:%call,Alloc) (heap:f:%call,Freed) }

std::string toString(const Facts &Fs) {
  std::string Out = "{";
  for (const Fact &F : Fs)
    Out += " (" + F.first + "," + toString(F.second) + ")";
  return Out + " }";
}

// ======== the double-free analysis of one function ========

class DoubleFreeAnalysis {
public:
  // constructor
  DoubleFreeAnalysis(Function &F, const PointsTo &PTS, ModuleSlotTracker &MST)
      : F(F), PTS(PTS), MST(MST) {
    /* Dev note:
    tells name tracker to work out name of this function's local variables,
    so nameOf gives the right %N names inside it.
    */
    MST.incorporateFunction(F);
  }

  // basically fills in the facts for In[I] and Out[I]
  // until applying the rules again would change nothing (the fixed point).
  void run() {
    // working que of instructions to process
    std::deque<Instruction *> Worklist;
    // set recording which instructions are currently in the queue
    std::set<Instruction *> OnWorklist;
    // for every instruction
    for (BasicBlock &BB : F)
      for (Instruction &I : BB) {
        // add them to working que
        Worklist.push_back(&I);
        // and working set
        OnWorklist.insert(&I);
      }

    // until the que is empty (i.e. until fixpoint)
    while (!Worklist.empty()) {
      // take the first instruction off the que
      Instruction *I = Worklist.front();
      Worklist.pop_front();
      OnWorklist.erase(I);

      // Start from an empty set and
      // add all facts from the OUT of every instruction that can run just before I. 
      // predecessorsOf(I) gives those instructions
      Facts NewIn;
      for (Instruction *Pred : predecessorsOf(I))
        NewIn.insert(Out[Pred].begin(), Out[Pred].end());
      In[I] = NewIn;

      // transfer applies this instruction's rule to its IN
      // only malloc and free change facts
      Facts NewOut = transfer(*I, NewIn);

      // if OUT changed
      if (NewOut != Out[I]) {
        // store the new OUT,
        Out[I] = NewOut;
        // if successors are not qued, add to que since we need recompute
        for (Instruction *Succ : successorsOf(I))
          if (OnWorklist.insert(Succ).second)
            Worklist.push_back(Succ);
      }
    }
  }


  // finds every free in the function and runs the double-free check on it
  // called from main after run() has finished, so the facts it uses are final
  void report(const std::map<std::string, std::string> &SiteLabel,
              unsigned &NumReports) {
    // for each instruction              
    for (BasicBlock &BB : F)
      for (Instruction &I : BB)
        // if instruction is free
        if (isCallTo(I, "free"))
          // run the check on that free (checks the In facts)
          /*
          Dev note:
          A double free is a question about the moment just before the free runs
          i.e. Is the object it's about to free possibly already freed? 
          that's exactly the IN of the free
          */
          check(I, In[&I], SiteLabel, NumReports);
  }

  // for verbose, print IN and OUT facts of each block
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
  // map that holds facts for IN and OUT of each instruction
  std::map<Instruction *, Facts> In, Out;

  // ---- finding predecessor/successor (used by run) ----

  // returns a list of instructions that can run just before I
  std::vector<Instruction *> predecessorsOf(Instruction *I) {
    // if I isn't the first instruction of its block, 
    // the only instruction that can run just before it is the one right above it
    if (Instruction *Prev = I->getPrevNode())
      return {Prev};
    // if I is the first instruction, 
    // it can be reached from the end of every block that jumps here
    std::vector<Instruction *> Result;
    for (BasicBlock *Pred : predecessors(I->getParent()))
      Result.push_back(Pred->getTerminator());
    return Result;
  }

  // returns a list of instructions that can run just after I
  std::vector<Instruction *> successorsOf(Instruction *I) {
    // if I isn't the last instruction of its block,
    // the only instruction that can run just after it is the one right below it
    if (Instruction *Next = I->getNextNode())
      return {Next};
    // if I is the last instruction,
    // it can be reach to the start of every block that it can jump to
    std::vector<Instruction *> Result;
    for (BasicBlock *Succ : successors(I->getParent()))
      Result.push_back(&Succ->front());
    return Result;
  }

  // ---- the transfer function: OUT = (IN - KILL) U GEN (used by run) ----

  // computes an instruction's OUT from its IN, using the lecture's formula
  Facts transfer(Instruction &I, const Facts &InFacts) {
    // create two empty sets of facts for gen and kill
    Facts Gen, Kill;
    // and let genKill fill them in for this instruction
    genKill(I, Gen, Kill);
    // Start from a copy of IN
    Facts Result = InFacts;
    // remove each KILL fact
    for (const Fact &K : Kill)
      Result.erase(K);
    // add all GEN facts
    Result.insert(Gen.begin(), Gen.end());
    return Result;
  }

  // 
  void genKill(Instruction &I, Facts &Gen, Facts &Kill) {
    // if instruction is malloc
    if (isCallTo(I, "malloc")) {
      // Site = the object's name, built from the function name and the local the result goes into.
      // e.g. heap:f:%call.
      std::string Site = "heap:" + F.getName().str() + ":" + nameOf(I, MST);
      Gen = {{Site, State::Alloc}};
      Kill = {{Site, State::Alloc}, {Site, State::Freed}};
    // if instruction is free
    } else if (isCallTo(I, "free")) {
      // P is the set of heap objects the free's argument may point to,
      std::set<std::string> P = heapObjectsOfArg(I);
      // for each heap object the free's argument may point to
      for (const std::string &Site : P)
        Gen.insert({Site, State::Freed});
      // only when P has exactly one object
      if (P.size() == 1)
        Kill = {{*P.begin(), State::Alloc}};
    }
  }

  // computes the heap objects I's argument may point to
  std::set<std::string> heapObjectsOfArg(Instruction &I) {
    // Gets the pointer passed to free
    const Value *Arg = cast<CallInst>(I).getArgOperand(0);
    // An empty set for the heap objects found.
    std::set<std::string> Result;
    // Looks up the argument in the points-to map and goes through what it may point to
    for (const std::string &Obj : PTS.query(F.getName().str(), nameOf(*Arg, MST)))
      // Keeps only names starting with heap
      if (Obj.rfind("heap:", 0) == 0)
        Result.insert(Obj);
    return Result;
  }

  // ---- the double-free check (used by report) ----

  // decides whether one free may be a double free, and if so prints a report line.
  // called by report for each free, with that free's IN facts.
  void check(Instruction &I, const Facts &InFacts,
             const std::map<std::string, std::string> &SiteLabel,
             unsigned &NumReports) {
    std::set<std::string> P = heapObjectsOfArg(I);
    // P is the set of heap objects this free may free. 
    // Each one is checked separately, since any of them could be the one freed twice.
    for (const std::string &Site : P) {
      /*
      Dev note:
      count returns 1 if the fact (object, Freed) is in IN, and 0 if not. 
      If it isn't, the object isn't freed on any path reaching this free, 
      so there's no problem with this object
      */
      if (!InFacts.count({Site, State::Freed}))
        continue;
      // "Definite" requires both:
      // 1. the argument can only be this object (P.size() == 1)
      // 2. IN has no (object, Alloc), meaning there's no path on which it's still allocated, so it's freed on every path.
      // Otherwise it's "possible".
      bool Definite = P.size() == 1 && !InFacts.count({Site, State::Alloc});
      // looks up the readable label for this object, e.g. malloc@line 7.
      auto Label = SiteLabel.find(Site);
      // Prints the report line, piece by piece
      outs() << fileOf(I) << ":" << lineOf(I) << ": "
             << (Definite ? "definite" : "possible") << " double free of "
             << (Label != SiteLabel.end() ? Label->second : Site) << " in "
             << F.getName() << "\n";
      ++NumReports;
    }
  }
};

// ======== main: load inputs, run the analysis on every function, report ========

int main(int argc, char **argv) {
  bool Verbose = argc == 4 && StringRef(argv[1]) == "-v";
  if (argc != 3 && !Verbose) {
    errs() << "usage: " << argv[0] << " [-v] <prog.ll> <prog.pts.json>\n";
    return 2;
  }
  // parse .ll file (program to analyze, in LLVM IR)
  const char *IRPath = argv[argc - 2];
  // parse .json file (pointer analysis result)
  const char *JSONPath = argv[argc - 1];

  // convert program into Module
  LLVMContext Context;
  SMDiagnostic Err;
  std::unique_ptr<Module> M = parseIRFile(IRPath, Err, Context);
  if (!M) { // error handling
    Err.print(argv[0], errs());
    return 2;
  }

  // convert pointer analysis result (in json) to map
  // Map: function (key 1), local variable (key 2) -> objects (value)
  PointsTo PTS;
  if (!PTS.load(JSONPath)) // error handling
    return 2;

  // just sth that needs to be set up so that nameOf can work out local variable names
  ModuleSlotTracker MST(M.get());

  // create map that bridges "heap:f:%var_name" to "malloc@line line_num" so that the report is more readable
  std::map<std::string, std::string> SiteLabel;
  // in each function
  for (Function &F : *M) {
    /* Dev note:
    tells name tracker to work out name of this function's local variables, 
    so nameOf gives the right %N names inside it.
    */
    MST.incorporateFunction(F);
    // in each block
    for (BasicBlock &BB : F)
    // in each instruction
      for (Instruction &I : BB)
      // if the instruction is malloc
        if (isCallTo(I, "malloc"))
        // add entry to map that connects that malloc call's heap object to line num
          SiteLabel["heap:" + F.getName().str() + ":" + nameOf(I, MST)] =
              "malloc@line " + std::to_string(lineOf(I));
  }

  unsigned NumReports = 0; // counter for double frees in program
  // for each function in the program
  for (Function &F : *M) {
    if (F.isDeclaration()) // skip declarations
      continue;
    // Create `DoubleFreeAnalysis` Object for this function
    DoubleFreeAnalysis Analysis(F, PTS, MST);
    // run the analysis (the worklist algorithm)
    // i.e. compute In and Out for every instruction in the function until fixpoint
    Analysis.run();

    if (Verbose) // for debug
      Analysis.printBlocks();
    
    // report the analysis result
    Analysis.report(SiteLabel, NumReports);
  }

  // if all clear
  if (NumReports == 0)
    outs() << "no double free found\n";
  // ow
  return NumReports == 0 ? 0 : 1;
}
