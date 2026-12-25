import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.program.model.listing.Function;
import ghidra.util.task.ConsoleTaskMonitor;

public class DecompileBinderSymbols extends ghidra.app.script.GhidraScript {
    @Override
    public void run() throws Exception {
        DecompInterface decomp = new DecompInterface();
        decomp.setOptions(new DecompileOptions());
        decomp.openProgram(currentProgram);
        String[] wanted = {"virtual_binder_driver_main", "virtual_binder_open",
                           "virtual_binder_ioctl", "virtual_binder_mmap"};
        for (String name : wanted) {
            Function f = getFunctionManager().getFunction(name);
            if (f == null) {
                println("FUNCTION_MISSING " + name);
                continue;
            }
            DecompileResults result = decomp.decompileFunction(f, 90, new ConsoleTaskMonitor());
            println("===== " + name + " " + f.getEntryPoint() + " =====");
            if (result.getDecompiledFunction() == null) {
                println("DECOMPILE_FAILED " + result.getErrorMessage());
            } else {
                println(result.getDecompiledFunction().getC());
            }
        }
        decomp.dispose();
    }
}

