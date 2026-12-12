import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.util.ProgramMemoryUtil;
import java.io.PrintWriter;
public class DumpXrefs extends GhidraScript {
  public void run() throws Exception {
    try(PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
      Address base=currentProgram.getImageBase();
      out.println("IMAGE_BASE "+base+"; offsets below are original ELF VA");
      for(int i=1;i<getScriptArgs().length;i++) {
        Address target=base.add(Long.decode(getScriptArgs()[i]));
        out.println("TARGET "+getScriptArgs()[i]);
        for(Reference ref:getReferencesTo(target)) {
          Address from=ref.getFromAddress();
          Function f=getFunctionContaining(from);
          out.println("REF 0x"+Long.toHexString(from.subtract(base))+" "+ref.getReferenceType()+" function="+(f==null?"unknown":"0x"+Long.toHexString(f.getEntryPoint().subtract(base))));
        }
        for(Address from:ProgramMemoryUtil.findDirectReferences(currentProgram,8,target,monitor))
          out.println("POINTER 0x"+Long.toHexString(from.subtract(base)));
        out.flush();
      }
    }
  }
}
