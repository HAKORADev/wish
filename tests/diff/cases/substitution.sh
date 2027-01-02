v=hello-world
echo "${v/-*/}"
echo "${v//l/L}"
echo "${v/#he/HE}"
echo "${v/%world/W}"
echo "${v/l}"
echo "${v/l/X}"
echo "${v/zz/NO}"
w=aXbXc
echo "${w//X/-}"
echo "${w/#aXb/B}"
