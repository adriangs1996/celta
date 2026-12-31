typedef int interface, impl, namespace, generic, Self;
interface count;
impl value;
namespace total;
generic (item);
struct Data { Self interface; };
#define ADD(a, b) ((a) + (b))
int main(void) {
  struct Data d = {};
  return ADD(d.interface, count) + total + item + value;
}
