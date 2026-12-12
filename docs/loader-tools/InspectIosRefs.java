// Inspect string xrefs, containing functions, and nearby socket import xrefs.
// Run after Ghidra analysis; arguments may be unused.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.util.LinkedHashSet;
import java.util.Set;

public class InspectIosRefs extends GhidraScript {
    private final Set<Function> functions = new LinkedHashSet<>();

    private void collect(Address address, String label) {
        println("TARGET " + label + " " + address);
        for (Reference ref : getReferencesTo(address)) {
            Function f = getFunctionContaining(ref.getFromAddress());
            println("  XREF " + ref.getFromAddress() + " type=" + ref.getReferenceType() +
                " function=" + (f == null ? "<none>" : f.getEntryPoint() + " " + f.getName()));
            if (f != null) functions.add(f);
        }
    }

    @Override
    public void run() throws Exception {
        collect(toAddr(0x1182096eeL), "twoyi_hal");
        collect(toAddr(0x1182096f8L), "TWOYI_SOCK");
        collect(toAddr(0x11830b86bL), "gfx_buffer_socket_path");
        for (long va : new long[]{0x10002a294L, 0x10002a3a4L, 0x100070de4L}) {
            Function f = getFunctionContaining(toAddr(va));
            println("CALLSITE " + toAddr(va) + " function=" +
                (f == null ? "<none>" : f.getEntryPoint() + " " + f.getName()));
            if (f != null) functions.add(f);
        }
        for (String wanted : new String[]{"socket", "connect", "bind", "listen", "accept", "send", "recv"}) {
            for (Symbol s : getSymbolTable().getSymbols(wanted)) {
                if (!s.isExternal()) continue;
                println("IMPORT " + s.getName() + " at " + s.getAddress());
                for (Reference ref : getReferencesTo(s.getAddress())) {
                    Function f = getFunctionContaining(ref.getFromAddress());
                    println("  IMPORT_XREF " + ref.getFromAddress() + " function=" +
                        (f == null ? "<none>" : f.getEntryPoint() + " " + f.getName()));
                    if (f != null) functions.add(f);
                }
            }
        }
        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        for (Function f : functions) {
            println("\n===== FUNCTION " + f.getEntryPoint() + " " + f.getName() + " =====");
            DecompileResults result = decomp.decompileFunction(f, 45, monitor);
            if (result.decompileCompleted() && result.getDecompiledFunction() != null) {
                println(result.getDecompiledFunction().getC());
            } else {
                println("DECOMPILE_FAILED " + result.getErrorMessage());
            }
        }
        decomp.dispose();
    }
}
