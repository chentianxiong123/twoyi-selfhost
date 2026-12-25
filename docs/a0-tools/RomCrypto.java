import java.nio.file.Files;
import java.nio.file.Path;
import java.security.*;
import java.security.interfaces.ECPublicKey;
import java.security.spec.*;
import java.math.BigInteger;

/** Offline JCA helper. It neither patches the APK nor modifies its trust store. */
public class RomCrypto {
    static final BigInteger ORDER = new BigInteger(
        "FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551", 16);

    public static void main(String[] args) throws Exception {
        if (args.length == 3 && args[0].equals("gen")) {
            KeyPairGenerator generator = KeyPairGenerator.getInstance("EC");
            generator.initialize(new ECGenParameterSpec("secp256r1"));
            KeyPair pair = generator.generateKeyPair();
            Files.write(Path.of(args[1]), pair.getPrivate().getEncoded());
            Files.write(Path.of(args[2]), pair.getPublic().getEncoded());
            return;
        }
        if (args.length != 4 || !(args[0].equals("verify") || args[0].equals("sign"))) {
            throw new IllegalArgumentException("gen private.pk8 public.der | verify/sign key.der message.bin signature.der");
        }
        KeyFactory factory = KeyFactory.getInstance("EC");
        Signature signature = Signature.getInstance("SHA256withECDSA");
        byte[] key = Files.readAllBytes(Path.of(args[1]));
        if (args[0].equals("verify")) {
            ECPublicKey publicKey = (ECPublicKey) factory.generatePublic(new X509EncodedKeySpec(key));
            if (publicKey.getParams().getCurve().getField().getFieldSize() != 256
                    || !ORDER.equals(publicKey.getParams().getOrder())) {
                throw new IllegalArgumentException("ROM trust key is not P-256");
            }
            signature.initVerify(publicKey);
            signature.update(Files.readAllBytes(Path.of(args[2])));
            if (!signature.verify(Files.readAllBytes(Path.of(args[3])))) {
                System.err.println("ROM signature is invalid");
                System.exit(1);
            }
        } else {
            signature.initSign(factory.generatePrivate(new PKCS8EncodedKeySpec(key)));
            signature.update(Files.readAllBytes(Path.of(args[2])));
            Files.write(Path.of(args[3]), signature.sign());
        }
    }
}
