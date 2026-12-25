import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;
public class DumpSelected extends ghidra.app.script.GhidraScript {
  public void run() throws Exception {
    DecompInterface di = new DecompInterface(); di.openProgram(currentProgram);
    try (PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
      out.println("IMAGE_BASE " + currentProgram.getImageBase());
      for (int i=1; i<getScriptArgs().length; i++) {
        long off = Long.decode(getScriptArgs()[i]);
        Function f = getFunctionContaining(currentProgram.getImageBase().add(off));
        if (f == null) {out.println("NO_FUNCTION " + Long.toHexString(off)); continue;}
        out.println("\n===== ELF " + Long.toHexString(off)+" -> "+f.getEntryPoint()+" "+f.getName()+" =====");
        DecompileResults r = di.decompileFunction(f,120,monitor);
        if (r.getDecompiledFunction()!=null) out.println(r.getDecompiledFunction().getC());
        else out.println("FAIL "+r.getErrorMessage());
      }
    }
    di.dispose();
  }
}
