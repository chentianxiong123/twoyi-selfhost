import java.io.PrintWriter;
public class DumpJniTables extends ghidra.app.script.GhidraScript {
  public void run() throws Exception {
    long bias = currentProgram.getImageBase().getOffset();
    try (PrintWriter out = new PrintWriter(getScriptArgs()[0])) {
      out.println("IMAGE_BASE "+currentProgram.getImageBase());
      long[] tables = {0x8e57e8L,0x8e58a8L};
      int[] counts = {7,3};
      for(int t=0;t<tables.length;t++) {
        for(int i=0;i<counts[t];i++) {
          long addr=tables[t]+24*i;
          out.printf("TABLE 0x%x ROW %d",tables[t],i);
          for(int j=0;j<3;j++) {
            long value=getLong(toAddr(bias+addr+8*j));
            out.printf(" 0x%x",value-bias);
          }
          out.println();
        }
      }
    }
  }
}
