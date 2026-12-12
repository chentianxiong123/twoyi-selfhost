import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;
public class DumpEntrypoints extends ghidra.app.script.GhidraScript {
  public void run() throws Exception {
    DecompInterface di=new DecompInterface();
    di.openProgram(currentProgram);
    try(PrintWriter out=new PrintWriter(getScriptArgs()[0])) {
      out.println("IMAGE_BASE "+currentProgram.getImageBase());
      for(int i=1;i<getScriptArgs().length;i++) {
        long off=Long.decode(getScriptArgs()[i]);
        Address a=currentProgram.getImageBase().add(off);
        Function f=getFunctionAt(a);
        if(f==null) {
          disassemble(a);
          f=createFunction(a,"entry_"+Long.toHexString(off));
        }
        out.println("\n===== ELF "+Long.toHexString(off)+" -> "+a+" =====");
        if(f==null) {out.println("NO_FUNCTION");continue;}
        DecompileResults r=di.decompileFunction(f,45,monitor);
        if(r.getDecompiledFunction()!=null) out.println(r.getDecompiledFunction().getC());
        else out.println("FAIL "+r.getErrorMessage());
        out.flush();
      }
    } finally {di.dispose();}
  }
}
