import com.google.zxing.*;
import com.google.zxing.common.HybridBinarizer;
import java.awt.image.BufferedImage;
import javax.imageio.ImageIO;
import java.io.File;
public class PhoneQrDecode {
 public static void main(String[] args)throws Exception{
  BufferedImage image=ImageIO.read(new File(args[0]));int w=image.getWidth(),h=image.getHeight();
  RGBLuminanceSource source=new RGBLuminanceSource(w,h,image.getRGB(0,0,w,h,null,0,w));
  String value=new MultiFormatReader().decode(new BinaryBitmap(new HybridBinarizer(source))).getText();
  String expected="https://app.rejoinflow.com/connect/device/aabbccddeeff#setup=1&pop=0123456789abcdef0123456789abcdef";
  if(!value.equals(expected))throw new Exception("Wrong device QR payload");
  System.out.println("Firmware QR decoded independently with ZXing: exact device URL and session PoP");
 }
}
