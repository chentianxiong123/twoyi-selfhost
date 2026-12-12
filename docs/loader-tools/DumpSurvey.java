import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.symbol.Reference;
import java.io.PrintWriter;
public class DumpSurvey extends ghidra.app.script.GhidraScript {
  public void run() throws Exception {
    DecompInterface di = new DecompInterface(); di.openProgram(currentProgram);
    try (PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
      out.println("IMAGE_BASE " + currentProgram.getImageBase());
      long[] targets = {0x29e20L,0x29e28L,0x29eb0L,0x1634cL,0x16520L,0x175b8L,0x17758L};
      for (long off : targets) {
        out.println("TARGET ELF " + Long.toHexString(off));
        for (Reference r : getReferencesTo(currentProgram.getImageBase().add(off))) {
          Function f = getFunctionContaining(r.getFromAddress());
          out.println("  REF " + r + " CONTAINING " + (f==null ? "NONE" : f.getEntryPoint()+" "+f.getName()));
        }
      }
      FunctionIterator fs = currentProgram.getFunctionManager().getFunctions(true);
      int n=0;
      while(fs.hasNext() && !monitor.isCancelled()) {
        Function f = fs.next();
        if(f.getEntryPoint().subtract(currentProgram.getImageBase()) >= 0x25800L || f.isExternal()) continue;
        out.println("\n===== FUNCTION " + f.getEntryPoint()+" "+f.getName()+" =====");
        DecompileResults r=di.decompileFunction(f,25,monitor);
        if(r.getDecompiledFunction()!=null) out.println(r.getDecompiledFunction().getC());
        else out.println("FAIL "+r.getErrorMessage());
        out.flush();
        n++;
      }
      out.println("COMPLETE FUNCTIONS " + n);
    } finally { di.dispose(); }
  }
}
