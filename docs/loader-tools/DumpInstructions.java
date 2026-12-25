import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import java.io.PrintWriter;

/** Bounded listing export for functions whose decompilation times out. */
public class DumpInstructions extends ghidra.app.script.GhidraScript {
  public void run() throws Exception {
    try (PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
      out.println("IMAGE_BASE " + currentProgram.getImageBase());
      for (int n = 1; n < getScriptArgs().length; n++) {
        long off = Long.decode(getScriptArgs()[n]);
        Address a = currentProgram.getImageBase().add(off);
        Function f = getFunctionAt(a);
        if (f == null) { disassemble(a); f = createFunction(a, "entry_" + Long.toHexString(off)); }
        out.println("FUNCTION ELF " + Long.toHexString(off));
        if (f == null) { out.println("NO_FUNCTION"); continue; }
        out.println("BODY " + f.getBody());
        InstructionIterator it = currentProgram.getListing().getInstructions(f.getBody(), true);
        int count = 0;
        while (it.hasNext() && !monitor.isCancelled()) {
          Instruction ins = it.next();
          out.printf("%x: %s%n", ins.getAddress().subtract(currentProgram.getImageBase()), ins);
          count++;
        }
        out.println("INSTRUCTIONS " + count);
        out.flush();
      }
    }
  }
}
